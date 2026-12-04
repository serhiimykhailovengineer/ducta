/**
 * @file Connection.hpp
 * @brief Private WebSocket connection over one TCP socket (RFC 6455)
 *
 * The connection never waits. poll() moves bytes and does the handshake; receive() gives the
 * complete messages (a fragmented message is joined) and answers ping and close frames.
 *
 * Buffers: one for the bytes that came, one for the bytes to send. With the embedded backend
 * each has DUCTA_WS_BUFFER_BYTES; a message that cannot fit closes the connection (status 1009).
 * The standard backend grows them up to kWSMaxBufferBytes.
 */

#ifndef DUCTA_NETWORK_PRIVATE_WEBSOCKET_CONNECTION_HPP
#define DUCTA_NETWORK_PRIVATE_WEBSOCKET_CONNECTION_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/StringView.hpp"
#include "ducta/Core/Types/Vector.hpp"

#include "ducta/Network/TCPSocket.hpp"
#include "ducta/Network/Private/Inbox.hpp"
#include "ducta/Network/Private/WebSocket/Frame.hpp"
#include "ducta/Network/Private/WebSocket/Handshake.hpp"

#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Network {
namespace Private {

#if defined(DUCTA_USE_EMBEDDED_BACKEND)
constexpr size_t kWSMaxBufferBytes = DUCTA_WS_BUFFER_BYTES;
#else
constexpr size_t kWSMaxBufferBytes = size_t{16} * 1024 * 1024;
#endif

/* Bytes of one read from the socket */
constexpr size_t kWSReadBytes = 4096;

/* Reads in one poll, so that a fast peer cannot keep the frame for a long time */
constexpr size_t kWSMaxReadsPerPoll = 64;

/* Longest HTTP head of a handshake */
constexpr size_t kWSMaxHeadBytes = kWSMaxBufferBytes < 4096 ? kWSMaxBufferBytes : 4096;

struct WSSettings
{
    StringView path;        // client: the path of the request
    StringView host;        // client: the Host header
    uint16_t port = 0;      // client: the Host header
    StringView subprotocol; // empty: none
    StringView name;        // for the log
};

class WSConnection
{
public:
    enum class Role
    {
        Server,
        Client
    };

public:
    /* Start the handshake on a new TCP connection */
    void start(TCPSocket& socket, Role role, WSSettings const& settings)
    {
        m_socket = &socket;
        m_role = role;
        m_settings = settings;
        m_state = State::Handshake;
        m_rx_size = 0;
        m_tx_size = 0;
        m_assembled = 0;
        m_message_opcode = 0;
        m_message_ready = false;
        m_close_after_flush = false;
        m_failed = false;
#if defined(DUCTA_USE_EMBEDDED_BACKEND)
        m_rx.resize(m_rx.max_size());
        m_tx.resize(m_tx.max_size());
#endif
        m_random ^= static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this)) ^ (++s_counter * 0x9E3779B9u);
        if (m_random == 0)
        {
            m_random = 0x2545F491u;
        }

        if (m_role == Role::Client)
        {
            queue_request();
        }
    }

    /* Forget the socket (the owner closes it) */
    void stop() noexcept
    {
        m_socket = nullptr;
        m_state = State::Closed;
    }

    bool is_active() const noexcept
    {
        return m_socket != nullptr;
    }

    /* true after the handshake */
    bool is_open() const noexcept
    {
        return m_socket != nullptr && m_state == State::Open && !m_close_after_flush && !m_failed;
    }

    /*
     * @brief Send the bytes that wait, read the bytes that came, do the handshake
     * @return false: the connection must close (lost, failed, closed by a close frame)
     */
    bool poll()
    {
        if (m_socket == nullptr || m_failed)
        {
            return false;
        }
        if (!flush() || !read())
        {
            return false;
        }
        if (m_state == State::Handshake && !handshake())
        {
            return false;
        }
        if (!flush())
        {
            return false;
        }
        if (m_close_after_flush && m_tx_size == 0)
        {
            return false;
        }
        return !m_failed;
    }

    /*
     * @brief Take the complete messages
     * @param inbox Gets each message as one item; nullptr: the messages are dropped
     */
    void receive(Inbox* inbox)
    {
        if (m_socket == nullptr || m_state != State::Open || m_failed)
        {
            return;
        }

        for (;;)
        {
            if (m_message_ready)
            {
                if (!deliver(inbox))
                {
                    break; // no space: the message waits for the next frame
                }
                continue;
            }
            if (!next_frame())
            {
                break;
            }
        }
        (void)flush();
    }

    /* Send one message; false if it does not fit in the send buffer */
    bool send(Span<uint8_t const> payload, bool text)
    {
        if (!is_open())
        {
            return false;
        }
        if (!queue_frame(text ? WSOpcode::Text : WSOpcode::Binary, payload))
        {
            return false;
        }
        (void)flush(); // an error closes the connection in the next poll()
        return true;
    }

    /* Send a close frame (status 1001, going away) if possible */
    void close_gracefully() noexcept
    {
        if (is_open())
        {
            uint8_t const status[2] = {0x03, 0xE9};
            if (queue_frame(WSOpcode::Close, Span<uint8_t const>{status, 2}))
            {
                (void)flush();
            }
        }
        stop();
    }

private:
    enum class State
    {
        Closed,
        Handshake,
        Open
    };

    using Buffer = Vector<uint8_t, DUCTA_WS_BUFFER_BYTES>;

    /* Room for size more bytes after used bytes of a buffer */
    static bool reserve(Buffer& buffer, size_t used, size_t size)
    {
        if (used + size > kWSMaxBufferBytes || used + size < used)
        {
            return false;
        }
#if !defined(DUCTA_USE_EMBEDDED_BACKEND)
        if (buffer.size() < used + size)
        {
            buffer.resize(used + size);
        }
#endif
        return buffer.size() >= used + size;
    }

    void fail(StringView reason)
    {
        if (!m_failed)
        {
            DUCTA_LOG_WARNING("{}: WebSocket connection closes ({})", m_settings.name, reason);
        }
        m_failed = true;
    }

    /* ---------- bytes ---------- */

    bool read()
    {
        for (size_t i = 0; i < kWSMaxReadsPerPoll; ++i)
        {
            size_t wanted = kWSReadBytes;
#if defined(DUCTA_USE_EMBEDDED_BACKEND)
            size_t const free = m_rx.size() - m_rx_size;
            if (free == 0)
            {
                return true; // the bytes wait in the system
            }
            wanted = free < wanted ? free : wanted;
#else
            if (!reserve(m_rx, m_rx_size, wanted))
            {
                return true;
            }
#endif
            auto received = m_socket->receive(Span<uint8_t>{m_rx.data() + m_rx_size, wanted}, Chrono::TimestampUS{0});
            if (!received)
            {
                fail(StringView{received.error().message.data(), received.error().message.size()});
                return false;
            }
            if (!*received)
            {
                return true;
            }
            if (**received == 0)
            {
                fail(StringView{"the other side closed the TCP connection"});
                return false;
            }
            m_rx_size += **received;
            if (**received < wanted)
            {
                return true;
            }
        }
        return true;
    }

    bool flush()
    {
        size_t sent_total = 0;
        while (sent_total < m_tx_size)
        {
            auto sent = m_socket->send(Span<uint8_t const>{m_tx.data() + sent_total, m_tx_size - sent_total});
            if (!sent)
            {
                fail(StringView{sent.error().message.data(), sent.error().message.size()});
                return false;
            }
            if (*sent == 0)
            {
                break;
            }
            sent_total += *sent;
        }
        erase(m_tx, m_tx_size, 0, sent_total);
        return true;
    }

    static void erase(Buffer& buffer, size_t& used, size_t from, size_t count) noexcept
    {
        if (count == 0)
        {
            return;
        }
        for (size_t i = from + count; i < used; ++i)
        {
            buffer[i - count] = buffer[i];
        }
        used -= count;
    }

    bool queue_bytes(StringView text)
    {
        if (!reserve(m_tx, m_tx_size, text.size()))
        {
            return false;
        }
        for (char const c : text)
        {
            m_tx[m_tx_size++] = static_cast<uint8_t>(c);
        }
        return true;
    }

    bool queue_number(unsigned value)
    {
        char digits[10];
        size_t count = 0;
        do
        {
            digits[count++] = static_cast<char>('0' + value % 10u);
            value /= 10u;
        } while (value != 0);
        char text[10];
        for (size_t i = 0; i < count; ++i)
        {
            text[i] = digits[count - 1 - i];
        }
        return queue_bytes(StringView{text, count});
    }

    bool queue_frame(WSOpcode opcode, Span<uint8_t const> payload)
    {
        uint8_t mask[4];
        uint8_t const* mask_pointer = nullptr;
        if (m_role == Role::Client)
        {
            m_random ^= m_random << 13;
            m_random ^= m_random >> 17;
            m_random ^= m_random << 5;
            mask[0] = static_cast<uint8_t>(m_random >> 24);
            mask[1] = static_cast<uint8_t>(m_random >> 16);
            mask[2] = static_cast<uint8_t>(m_random >> 8);
            mask[3] = static_cast<uint8_t>(m_random);
            mask_pointer = mask;
        }

        uint8_t header[kWSMaxHeaderBytes];
        size_t const header_size = ws_write_header(header, opcode, true, payload.size(), mask_pointer);
        if (!reserve(m_tx, m_tx_size, header_size + payload.size()))
        {
            return false;
        }

        for (size_t i = 0; i < header_size; ++i)
        {
            m_tx[m_tx_size + i] = header[i];
        }
        uint8_t* const body = m_tx.data() + m_tx_size + header_size;
        for (size_t i = 0; i < payload.size(); ++i)
        {
            body[i] = payload[i];
        }
        if (mask_pointer != nullptr)
        {
            ws_apply_mask(body, payload.size(), mask_pointer);
        }
        m_tx_size += header_size + payload.size();
        return true;
    }

    /* ---------- handshake ---------- */

    void queue_request()
    {
        m_key = ws_client_key(m_random);
        StringView const path = m_settings.path.empty() ? StringView{"/"} : m_settings.path;
        bool ok = queue_bytes("GET ") && queue_bytes(path) && queue_bytes(" HTTP/1.1\r\nHost: ") &&
                  queue_bytes(m_settings.host) && queue_bytes(":") && queue_number(m_settings.port) &&
                  queue_bytes("\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ") &&
                  queue_bytes(StringView{m_key.data(), 24}) && queue_bytes("\r\nSec-WebSocket-Version: 13\r\n");
        if (ok && !m_settings.subprotocol.empty())
        {
            ok = queue_bytes("Sec-WebSocket-Protocol: ") && queue_bytes(m_settings.subprotocol) && queue_bytes("\r\n");
        }
        ok = ok && queue_bytes("\r\n");
        if (!ok)
        {
            fail(StringView{"the handshake request does not fit in the send buffer"});
        }
    }

    bool handshake()
    {
        size_t const head_size = http_head_size(Span<uint8_t const>{m_rx.data(), m_rx_size});
        if (head_size == 0)
        {
            if (m_rx_size >= kWSMaxHeadBytes)
            {
                fail(StringView{"the handshake is too long"});
                return false;
            }
            return true;
        }

        StringView const head{reinterpret_cast<char const*>(m_rx.data()), head_size};
        bool const ok = m_role == Role::Server ? answer_request(head) : check_response(head);
        erase(m_rx, m_rx_size, 0, head_size);
        if (!ok)
        {
            return !m_failed;
        }
        m_state = State::Open;
        DUCTA_LOG_INFO("{}: WebSocket connection is open", m_settings.name);
        return true;
    }

    bool answer_request(StringView head)
    {
        StringView const key = http_header(head, "Sec-WebSocket-Key");
        bool const valid = http_first_line(head).substr(0, 4) == StringView{"GET "} &&
                           http_list_has(http_header(head, "Upgrade"), "websocket") && key.size() == 24;
        if (!valid)
        {
            (void)queue_bytes("HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
            m_close_after_flush = true;
            DUCTA_LOG_WARNING("{}: a request is not a WebSocket handshake", m_settings.name);
            return false;
        }

        WSKeyText const accept = ws_accept_key(key);
        bool ok = queue_bytes("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                              "Sec-WebSocket-Accept: ") &&
                  queue_bytes(text_of(accept)) && queue_bytes("\r\n");
        if (ok && !m_settings.subprotocol.empty() &&
            http_list_has(http_header(head, "Sec-WebSocket-Protocol"), m_settings.subprotocol))
        {
            ok = queue_bytes("Sec-WebSocket-Protocol: ") && queue_bytes(m_settings.subprotocol) && queue_bytes("\r\n");
        }
        ok = ok && queue_bytes("\r\n");
        if (!ok)
        {
            fail(StringView{"the handshake answer does not fit in the send buffer"});
            return false;
        }
        return true;
    }

    bool check_response(StringView head)
    {
        StringView const status = http_first_line(head);
        if (status.find(" 101") == StringView::npos)
        {
            fail(StringView{"the server did not accept the handshake"});
            return false;
        }
        WSKeyText const expected = ws_accept_key(StringView{m_key.data(), 24});
        if (http_header(head, "Sec-WebSocket-Accept") != text_of(expected))
        {
            fail(StringView{"Sec-WebSocket-Accept is not correct"});
            return false;
        }
        return true;
    }

    /* ---------- frames ---------- */

    /* Process one frame; false if no complete frame waits (or the connection failed) */
    bool next_frame()
    {
        WSFrameHeader header;
        Span<uint8_t const> const waiting{m_rx.data() + m_assembled, m_rx_size - m_assembled};
        WSParse const parse = ws_parse_header(waiting, header);
        if (parse == WSParse::Invalid)
        {
            protocol_error(1002, StringView{"a frame is not valid"});
            return false;
        }
        if (parse == WSParse::Incomplete)
        {
            return false;
        }

        bool const must_be_masked = m_role == Role::Server;
        if (header.masked != must_be_masked)
        {
            protocol_error(1002, StringView{"the mask of a frame is not correct"});
            return false;
        }

        uint64_t const frame_size = header.header_size + header.payload_size;
        if (header.payload_size > kWSMaxBufferBytes || m_assembled + frame_size > kWSMaxBufferBytes)
        {
            protocol_error(1009, StringView{"a message is too large"});
            return false;
        }
        if (m_rx_size - m_assembled < frame_size)
        {
            return false; // wait for the rest of the frame
        }

        size_t const payload_size = static_cast<size_t>(header.payload_size);
        uint8_t* const payload = m_rx.data() + m_assembled + header.header_size;
        if (header.masked)
        {
            ws_apply_mask(payload, payload_size, header.mask);
        }

        uint8_t const opcode = header.opcode;
        if ((opcode & 0x08u) != 0)
        {
            return control_frame(header, payload, payload_size);
        }
        return data_frame(header, payload_size);
    }

    bool control_frame(WSFrameHeader const& header, uint8_t const* payload, size_t payload_size)
    {
        if (!header.fin || payload_size > 125)
        {
            protocol_error(1002, StringView{"a control frame is not valid"});
            return false;
        }

        uint8_t copy[125];
        for (size_t i = 0; i < payload_size; ++i)
        {
            copy[i] = payload[i];
        }
        erase(m_rx, m_rx_size, m_assembled, header.header_size + payload_size);

        switch (static_cast<WSOpcode>(header.opcode))
        {
        case WSOpcode::Ping:
            (void)queue_frame(WSOpcode::Pong, Span<uint8_t const>{copy, payload_size});
            return true;
        case WSOpcode::Pong:
            return true;
        case WSOpcode::Close:
            (void)queue_frame(WSOpcode::Close, Span<uint8_t const>{copy, payload_size >= 2 ? size_t{2} : size_t{0}});
            m_close_after_flush = true;
            DUCTA_LOG_INFO("{}: the other side closes the WebSocket connection", m_settings.name);
            return false;
        default:
            protocol_error(1002, StringView{"an opcode is not known"});
            return false;
        }
    }

    bool data_frame(WSFrameHeader const& header, size_t payload_size)
    {
        auto const opcode = static_cast<WSOpcode>(header.opcode);
        if (opcode == WSOpcode::Continuation)
        {
            if (m_message_opcode == 0)
            {
                protocol_error(1002, StringView{"a continuation frame without a message"});
                return false;
            }
        }
        else if (opcode == WSOpcode::Text || opcode == WSOpcode::Binary)
        {
            if (m_message_opcode != 0)
            {
                protocol_error(1002, StringView{"a new message before the end of the last one"});
                return false;
            }
            m_message_opcode = header.opcode;
        }
        else
        {
            protocol_error(1002, StringView{"an opcode is not known"});
            return false;
        }

        /* The payload joins the bytes of the message at the start of the buffer */
        erase(m_rx, m_rx_size, m_assembled, header.header_size);
        m_assembled += payload_size;

        if (header.fin)
        {
            m_message_ready = true;
        }
        return true;
    }

    bool deliver(Inbox* inbox)
    {
        if (inbox != nullptr)
        {
            if (!inbox->can_add_piece())
            {
                return false;
            }
            Span<uint8_t> const space = inbox->space(m_assembled, m_assembled);
            if (space.size() < m_assembled || (space.empty() && m_assembled != 0))
            {
                if (inbox->empty())
                {
                    /* Even an empty inbox cannot take it: it never fits */
                    DUCTA_LOG_WARNING("{}: a WebSocket message of {} bytes is dropped (larger than "
                                      "DUCTA_RECEIVE_BUFFER_BYTES)",
                                      m_settings.name, static_cast<unsigned long>(m_assembled));
                    inbox = nullptr;
                }
                else
                {
                    return false;
                }
            }
        }
        if (inbox != nullptr)
        {
            Span<uint8_t> const space = inbox->space(m_assembled, m_assembled);
            for (size_t i = 0; i < m_assembled; ++i)
            {
                space[i] = m_rx[i];
            }
            inbox->commit(m_assembled, true);
        }

        erase(m_rx, m_rx_size, 0, m_assembled);
        m_assembled = 0;
        m_message_opcode = 0;
        m_message_ready = false;
        return true;
    }

    void protocol_error(uint16_t status, StringView reason)
    {
        uint8_t const code[2] = {static_cast<uint8_t>(status >> 8), static_cast<uint8_t>(status)};
        (void)queue_frame(WSOpcode::Close, Span<uint8_t const>{code, 2});
        m_close_after_flush = true;
        DUCTA_LOG_WARNING("{}: WebSocket protocol error ({}); the connection closes", m_settings.name, reason);
    }

private:
    TCPSocket* m_socket = nullptr;
    Role m_role = Role::Server;
    WSSettings m_settings;
    State m_state = State::Closed;

    Buffer m_rx;
    size_t m_rx_size = 0;
    size_t m_assembled = 0; // bytes of the message at the start of m_rx
    uint8_t m_message_opcode = 0;
    bool m_message_ready = false;

    Buffer m_tx;
    size_t m_tx_size = 0;

    bool m_close_after_flush = false;
    bool m_failed = false;
    WSKeyText m_key{};
    uint32_t m_random = 0x9E3779B9u;

    static inline uint32_t s_counter = 0;
};

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_WEBSOCKET_CONNECTION_HPP
