/**
 * @file Connection.hpp
 * @brief Private WebSocket connection over one TCP socket (RFC 6455)
 *
 * The connection never waits. poll() moves bytes and does the opening handshake; receive() gives
 * the complete messages (a fragmented message is joined) and answers ping and close frames.
 *
 * Buffers: one for the bytes that came, one for the bytes to send. With the embedded backend
 * each has DUCTA_WS_BUFFER_BYTES; a message that cannot fit closes the connection (status 1009).
 * The standard backend grows them up to kWSMaxBufferBytes.
 *
 * Work in one call is bounded: at most kWSMaxReadsPerPoll reads and kWSMaxFramesPerReceive
 * frames. The frames are parsed with a cursor; the buffer moves once at the end of receive().
 * A client must finish the opening handshake in DUCTA_WS_HANDSHAKE_TIMEOUT_MS, else the
 * connection closes (an idle connection cannot keep a place of the server).
 */

#ifndef DUCTA_NETWORK_PRIVATE_WEBSOCKET_CONNECTION_HPP
#define DUCTA_NETWORK_PRIVATE_WEBSOCKET_CONNECTION_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/StringView.hpp"
#include "ducta/Core/Types/Vector.hpp"

#include "ducta/Chrono/Chrono.hpp"

#include "ducta/Network/TCPSocket.hpp"
#include "ducta/Network/Private/Inbox.hpp"
#include "ducta/Network/Private/WebSocket/Frame.hpp"
#include "ducta/Network/Private/WebSocket/Handshake.hpp"
#include "ducta/Network/Private/WebSocket/Random.hpp"
#include "ducta/Network/Private/WebSocket/UTF8.hpp"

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

/* Frames in one receive(); the next ones wait for the next call */
constexpr size_t kWSMaxFramesPerReceive = 1024;

/* Longest HTTP head of a handshake */
constexpr size_t kWSMaxHeadBytes = kWSMaxBufferBytes < 4096 ? kWSMaxBufferBytes : 4096;

/* Longest payload of a control frame */
constexpr size_t kWSMaxControlBytes = 125;

struct WSSettings
{
    StringView path;        // client: the path of the request
    StringView host;        // client: the Host header
    uint16_t port = 0;      // client: the Host header
    StringView subprotocol; // empty: none
    StringView name;        // for the log
};

/* true if a close status can be on the wire (RFC 6455, 7.4) */
inline bool ws_close_status_valid(uint16_t status) noexcept
{
    if (status >= 3000 && status <= 4999)
    {
        return true;
    }
    return (status >= 1000 && status <= 1003) || (status >= 1007 && status <= 1014);
}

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
        m_started = Chrono::getSteadyTimestampUS();
        m_rx_size = 0;
        m_head = 0;
        m_assembled = 0;
        m_parse = 0;
        m_tx_size = 0;
        m_message_opcode = 0;
        m_message_ready = false;
        m_peer_closed = false;
        m_drained = false;
        m_pong.pending = false;
        m_close.pending = false;
        m_close_after_flush = false;
        m_failed = false;
#if defined(DUCTA_USE_EMBEDDED_BACKEND)
        m_rx.resize(m_rx.max_size());
        m_tx.resize(m_tx.max_size());
#endif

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

    /* true after the handshake, while messages can go */
    bool is_open() const noexcept
    {
        return m_socket != nullptr && m_state == State::Open && !m_close_after_flush && !m_close.pending &&
               !m_failed;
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
        if (!flush_all() || !read())
        {
            return false;
        }
        if (m_state == State::Handshake && !m_close_after_flush)
        {
            if (!handshake())
            {
                return false;
            }
            if (m_state == State::Handshake && !m_close_after_flush && handshake_expired())
            {
                fail(StringView{"the opening handshake did not finish in time"});
                return false;
            }
        }
        if (!flush_all())
        {
            return false;
        }
        if (m_close_after_flush && m_tx_size == 0 && !m_close.pending)
        {
            return false;
        }
        if (m_peer_closed && (m_state != State::Open || m_drained))
        {
            /* The other side closed TCP and every complete message is delivered */
            fail(StringView{"the other side closed the TCP connection"});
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
        if (m_socket == nullptr || m_state != State::Open || m_failed || m_close_after_flush)
        {
            return;
        }

        bool waiting = false; // a complete message waits for space in the inbox
        for (size_t frames = 0; frames < kWSMaxFramesPerReceive; ++frames)
        {
            if (m_message_ready)
            {
                if (!deliver(inbox))
                {
                    waiting = true;
                    break;
                }
                continue;
            }
            if (!next_frame())
            {
                break;
            }
        }
        compact();
        m_drained = !waiting && !m_message_ready && !complete_frame_waits();
        (void)flush_all();
    }

    /* Send one message of the bytes of head and then body; false if it does not fit */
    bool send(Span<uint8_t const> head, Span<uint8_t const> body, bool text)
    {
        if (!is_open())
        {
            return false;
        }
        if (!queue_frame(text ? WSOpcode::Text : WSOpcode::Binary, head, body))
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

    /* A control frame that waits for space in the send buffer */
    struct PendingControl
    {
        bool pending = false;
        uint8_t payload[kWSMaxControlBytes] = {};
        size_t size = 0;
    };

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

    static void copy_down(uint8_t* data, size_t to, size_t from, size_t count) noexcept
    {
        /* to <= from: an ascending copy is correct for overlapping ranges */
        for (size_t i = 0; i < count; ++i)
        {
            data[to + i] = data[from + i];
        }
    }

    void fail(StringView reason)
    {
        if (!m_failed)
        {
            DUCTA_LOG_WARNING("{}: WebSocket connection closes ({})", m_settings.name, reason);
        }
        m_failed = true;
    }

    bool handshake_expired() const
    {
        auto const elapsed = Chrono::getSteadyTimestampUS() - m_started;
        return elapsed > Chrono::TimestampUS{static_cast<int64_t>(DUCTA_WS_HANDSHAKE_TIMEOUT_MS) * 1000};
    }

    /* ---------- bytes ---------- */

    bool read()
    {
        if (m_peer_closed)
        {
            return true;
        }
        for (size_t i = 0; i < kWSMaxReadsPerPoll; ++i)
        {
            size_t const room = kWSMaxBufferBytes - m_rx_size;
            if (room == 0)
            {
                return true; // the bytes wait in the system
            }
            size_t const wanted = room < kWSReadBytes ? room : kWSReadBytes;
            if (!reserve(m_rx, m_rx_size, wanted))
            {
                return true;
            }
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
                /* Deliver the complete messages that came before; poll() closes after that */
                m_peer_closed = true;
                return true;
            }
            m_rx_size += **received;
            m_drained = false;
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
        copy_down(m_tx.data(), 0, sent_total, m_tx_size - sent_total);
        m_tx_size -= sent_total;
        return true;
    }

    /* Send the bytes that wait, then the control frames that wait for space */
    bool flush_all()
    {
        if (!flush())
        {
            return false;
        }
        if (m_pong.pending &&
            queue_frame(WSOpcode::Pong, Span<uint8_t const>{m_pong.payload, m_pong.size}))
        {
            m_pong.pending = false;
        }
        if (m_close.pending && queue_frame(WSOpcode::Close, Span<uint8_t const>{m_close.payload, m_close.size}))
        {
            m_close.pending = false;
            m_close_after_flush = true;
        }
        return flush();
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

    bool queue_frame(WSOpcode opcode, Span<uint8_t const> head, Span<uint8_t const> body = {})
    {
        size_t const payload_size = head.size() + body.size();
        uint8_t mask[4];
        uint8_t const* mask_pointer = nullptr;
        if (m_role == Role::Client)
        {
            if (!secure_random(mask, sizeof(mask)))
            {
                fail(StringView{"the secure random source failed"});
                return false;
            }
            mask_pointer = mask;
        }

        uint8_t header[kWSMaxHeaderBytes];
        size_t const header_size = ws_write_header(header, opcode, true, payload_size, mask_pointer);
        if (!reserve(m_tx, m_tx_size, header_size + payload_size))
        {
            return false;
        }

        for (size_t i = 0; i < header_size; ++i)
        {
            m_tx[m_tx_size + i] = header[i];
        }
        uint8_t* const payload = m_tx.data() + m_tx_size + header_size;
        for (size_t i = 0; i < head.size(); ++i)
        {
            payload[i] = head[i];
        }
        for (size_t i = 0; i < body.size(); ++i)
        {
            payload[head.size() + i] = body[i];
        }
        if (mask_pointer != nullptr)
        {
            ws_apply_mask(payload, payload_size, mask_pointer);
        }
        m_tx_size += header_size + payload_size;
        return true;
    }

    /* A control frame now, or when the send buffer has space */
    void queue_control(PendingControl& slot, WSOpcode opcode, uint8_t const* payload, size_t size)
    {
        for (size_t i = 0; i < size; ++i)
        {
            slot.payload[i] = payload[i];
        }
        slot.size = size;
        slot.pending = !queue_frame(opcode, Span<uint8_t const>{slot.payload, size});
    }

    /* Close with a status: the close frame goes now or when the send buffer has space */
    void close_with(uint16_t status, StringView reason)
    {
        uint8_t const code[2] = {static_cast<uint8_t>(status >> 8), static_cast<uint8_t>(status)};
        queue_control(m_close, WSOpcode::Close, code, 2);
        if (!m_close.pending)
        {
            m_close_after_flush = true;
        }
        DUCTA_LOG_WARNING("{}: WebSocket connection closes with status {} ({})", m_settings.name,
                          static_cast<unsigned>(status), reason);
    }

    /* ---------- handshake ---------- */

    void queue_request()
    {
        uint8_t random[16];
        if (!secure_random(random, sizeof(random)))
        {
            fail(StringView{"the secure random source failed"});
            return;
        }
        m_key = ws_client_key(random);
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
        if (head_size > kWSMaxHeadBytes || (head_size == 0 && m_rx_size >= kWSMaxHeadBytes))
        {
            fail(StringView{"the handshake is too long"});
            return false;
        }
        if (head_size == 0)
        {
            if (m_peer_closed)
            {
                fail(StringView{"the other side closed the TCP connection during the handshake"});
                return false;
            }
            return true;
        }

        StringView const head{reinterpret_cast<char const*>(m_rx.data()), head_size};
        bool const ok = m_role == Role::Server ? answer_request(head) : check_response(head);
        copy_down(m_rx.data(), 0, head_size, m_rx_size - head_size);
        m_rx_size -= head_size;
        if (!ok)
        {
            return !m_failed;
        }
        m_state = State::Open;
        m_drained = false;
        DUCTA_LOG_INFO("{}: WebSocket connection is open", m_settings.name);
        return true;
    }

    /* The answer of a request that is not a correct upgrade: the connection closes after it */
    void refuse(StringView status_line, StringView reason)
    {
        (void)(queue_bytes(status_line) && queue_bytes("\r\nConnection: close\r\nContent-Length: 0\r\n") &&
               (status_line.substr(9, 3) != StringView{"426"} || queue_bytes("Sec-WebSocket-Version: 13\r\n")) &&
               queue_bytes("\r\n"));
        m_close_after_flush = true;
        DUCTA_LOG_WARNING("{}: a request is refused ({})", m_settings.name, reason);
    }

    bool answer_request(StringView head)
    {
        /* RFC 6455, 4.2.1: GET, HTTP/1.1 or higher, Host, Upgrade, Connection, key, version 13 */
        StringView const line = http_first_line(head);
        size_t const space = line.rfind(' ');
        StringView const version = space == StringView::npos ? StringView{} : line.substr(space + 1);
        bool const http_1_1 = version == StringView{"HTTP/1.1"} ||
                              (version.size() == 8 && version.substr(0, 5) == StringView{"HTTP/"} &&
                               version[5] >= '2' && version[5] <= '9');
        if (line.substr(0, 4) != StringView{"GET "} || !http_1_1 || http_header(head, "Host").empty() ||
            !http_list_has(http_header(head, "Upgrade"), "websocket") ||
            !http_list_has(http_header(head, "Connection"), "upgrade") ||
            !ws_key_valid(http_header(head, "Sec-WebSocket-Key")))
        {
            refuse("HTTP/1.1 400 Bad Request", "it is not a correct WebSocket upgrade");
            return false;
        }
        if (http_header(head, "Sec-WebSocket-Version") != StringView{"13"})
        {
            refuse("HTTP/1.1 426 Upgrade Required", "the WebSocket version is not 13");
            return false;
        }

        WSKeyText const accept = ws_accept_key(http_header(head, "Sec-WebSocket-Key"));
        bool ok = queue_bytes("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                              "Sec-WebSocket-Accept: ") &&
                  queue_bytes(text_of(accept)) && queue_bytes("\r\n");
        /* Subprotocol tokens are case-sensitive (RFC 6455, 4.1) */
        if (ok && !m_settings.subprotocol.empty() &&
            http_list_has(http_header(head, "Sec-WebSocket-Protocol"), m_settings.subprotocol, true))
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
        /* RFC 6455, 4.1: status 101, Upgrade, Connection, accept key; only what was asked for */
        StringView const status = http_first_line(head);
        bool const status_ok = status.substr(0, 13) == StringView{"HTTP/1.1 101 "} || status == StringView{"HTTP/1.1 101"};
        WSKeyText const expected = ws_accept_key(StringView{m_key.data(), 24});
        StringView const protocol = http_header(head, "Sec-WebSocket-Protocol");

        StringView reason;
        if (!status_ok)
        {
            reason = "the server did not answer 101";
        }
        else if (!http_list_has(http_header(head, "Upgrade"), "websocket") ||
                 !http_list_has(http_header(head, "Connection"), "upgrade"))
        {
            reason = "the answer has no Upgrade: websocket and Connection: Upgrade";
        }
        else if (http_header(head, "Sec-WebSocket-Accept") != text_of(expected))
        {
            reason = "Sec-WebSocket-Accept is not correct";
        }
        else if (!protocol.empty() && protocol != m_settings.subprotocol)
        {
            reason = "the server selected a subprotocol that the client did not ask for";
        }
        else if (!http_header(head, "Sec-WebSocket-Extensions").empty())
        {
            reason = "the server selected an extension that the client did not ask for";
        }
        if (!reason.empty())
        {
            fail(reason);
            return false;
        }
        return true;
    }

    /* ---------- frames ---------- */

    /* Buffer: [m_head, m_assembled) the message so far, [m_assembled, m_parse) used frames,
     * [m_parse, m_rx_size) bytes that are not parsed yet */

    bool complete_frame_waits() const
    {
        WSFrameHeader header;
        Span<uint8_t const> const waiting{m_rx.data() + m_parse, m_rx_size - m_parse};
        WSParse const parse = ws_parse_header(waiting, header);
        if (parse != WSParse::Complete)
        {
            return parse == WSParse::Invalid;
        }
        return header.header_size + header.payload_size <= waiting.size();
    }

    /* Process one frame; false if no complete frame waits (or the connection closes) */
    bool next_frame()
    {
        WSFrameHeader header;
        Span<uint8_t const> const waiting{m_rx.data() + m_parse, m_rx_size - m_parse};
        WSParse const parse = ws_parse_header(waiting, header);
        if (parse == WSParse::Invalid)
        {
            close_with(1002, StringView{"a frame is not valid"});
            return false;
        }
        if (parse == WSParse::Incomplete)
        {
            return false;
        }

        bool const must_be_masked = m_role == Role::Server;
        if (header.masked != must_be_masked)
        {
            close_with(1002, StringView{"the mask of a frame is not correct"});
            return false;
        }

        uint64_t const frame_size = header.header_size + header.payload_size;
        if (header.payload_size > kWSMaxBufferBytes ||
            (m_assembled - m_head) + frame_size > kWSMaxBufferBytes)
        {
            close_with(1009, StringView{"a message is too large"});
            return false;
        }
        if (waiting.size() < frame_size)
        {
            return false; // wait for the rest of the frame
        }

        size_t const payload_size = static_cast<size_t>(header.payload_size);
        size_t const payload_at = m_parse + header.header_size;
        if (header.masked)
        {
            ws_apply_mask(m_rx.data() + payload_at, payload_size, header.mask);
        }
        m_parse += static_cast<size_t>(frame_size);

        if ((header.opcode & 0x08u) != 0)
        {
            return control_frame(header, payload_at, payload_size);
        }
        return data_frame(header, payload_at, payload_size);
    }

    bool control_frame(WSFrameHeader const& header, size_t payload_at, size_t payload_size)
    {
        if (!header.fin || payload_size > kWSMaxControlBytes)
        {
            close_with(1002, StringView{"a control frame is not valid"});
            return false;
        }
        uint8_t const* const payload = m_rx.data() + payload_at;

        switch (static_cast<WSOpcode>(header.opcode))
        {
        case WSOpcode::Ping:
            /* A pong for the last ping; it waits if the send buffer is full (RFC 6455, 5.5.3) */
            queue_control(m_pong, WSOpcode::Pong, payload, payload_size);
            return true;
        case WSOpcode::Pong:
            return true;
        case WSOpcode::Close:
            return close_frame(payload, payload_size);
        default:
            close_with(1002, StringView{"an opcode is not known"});
            return false;
        }
    }

    bool close_frame(uint8_t const* payload, size_t payload_size)
    {
        if (payload_size == 1)
        {
            close_with(1002, StringView{"a close frame has one byte"});
            return false;
        }
        uint8_t reply[2] = {0x03, 0xE8}; // 1000 if the frame has no status
        if (payload_size >= 2)
        {
            auto const status = static_cast<uint16_t>((payload[0] << 8) | payload[1]);
            if (!ws_close_status_valid(status))
            {
                close_with(1002, StringView{"a close status is not allowed"});
                return false;
            }
            if (!utf8_valid(payload + 2, payload_size - 2))
            {
                close_with(1007, StringView{"a close reason is not UTF-8"});
                return false;
            }
            reply[0] = payload[0];
            reply[1] = payload[1];
        }
        queue_control(m_close, WSOpcode::Close, reply, 2);
        if (!m_close.pending)
        {
            m_close_after_flush = true;
        }
        DUCTA_LOG_INFO("{}: the other side closes the WebSocket connection", m_settings.name);
        return false;
    }

    bool data_frame(WSFrameHeader const& header, size_t payload_at, size_t payload_size)
    {
        auto const opcode = static_cast<WSOpcode>(header.opcode);
        if (opcode == WSOpcode::Continuation)
        {
            if (m_message_opcode == 0)
            {
                close_with(1002, StringView{"a continuation frame without a message"});
                return false;
            }
        }
        else if (opcode == WSOpcode::Text || opcode == WSOpcode::Binary)
        {
            if (m_message_opcode != 0)
            {
                close_with(1002, StringView{"a new message before the end of the last one"});
                return false;
            }
            m_message_opcode = header.opcode;
        }
        else
        {
            close_with(1002, StringView{"an opcode is not known"});
            return false;
        }

        /* The payload joins the bytes of the message (one copy of each payload byte) */
        copy_down(m_rx.data(), m_assembled, payload_at, payload_size);
        m_assembled += payload_size;

        if (header.fin)
        {
            if (m_message_opcode == static_cast<uint8_t>(WSOpcode::Text) &&
                !utf8_valid(m_rx.data() + m_head, m_assembled - m_head))
            {
                close_with(1007, StringView{"a text message is not UTF-8"});
                return false;
            }
            m_message_ready = true;
        }
        return true;
    }

    bool deliver(Inbox* inbox)
    {
        size_t const size = m_assembled - m_head;
        if (inbox != nullptr)
        {
            if (!inbox->can_add_piece())
            {
                return false;
            }
            Span<uint8_t> const space = inbox->space(size, size);
            if (space.size() < size || (space.empty() && size != 0))
            {
                if (!inbox->empty())
                {
                    return false; // the next frame has space
                }
                /* Even an empty inbox cannot take it: it never fits */
                DUCTA_LOG_WARNING("{}: a WebSocket message of {} bytes is dropped (larger than "
                                  "DUCTA_RECEIVE_BUFFER_BYTES)",
                                  m_settings.name, static_cast<unsigned long>(size));
                inbox = nullptr;
            }
        }
        if (inbox != nullptr)
        {
            Span<uint8_t> const space = inbox->space(size, size);
            for (size_t i = 0; i < size; ++i)
            {
                space[i] = m_rx[m_head + i];
            }
            inbox->commit(size, true);
        }

        /* The message is out: the next one starts at the cursor */
        m_head = m_parse;
        m_assembled = m_parse;
        m_message_opcode = 0;
        m_message_ready = false;
        return true;
    }

    /* Move the bytes that are still needed to the start of the buffer (once per receive) */
    void compact() noexcept
    {
        if (m_head == 0 && m_assembled == m_parse)
        {
            return;
        }
        size_t const assembled = m_assembled - m_head;
        copy_down(m_rx.data(), 0, m_head, assembled);
        /* [m_assembled, m_parse) holds used frames: the unparsed bytes follow the message */
        copy_down(m_rx.data(), assembled, m_parse, m_rx_size - m_parse);
        m_rx_size = assembled + (m_rx_size - m_parse);
        m_head = 0;
        m_assembled = assembled;
        m_parse = assembled;
    }

private:
    TCPSocket* m_socket = nullptr;
    Role m_role = Role::Server;
    WSSettings m_settings;
    State m_state = State::Closed;
    Chrono::TimestampUS m_started{0};

    Buffer m_rx;
    size_t m_rx_size = 0;
    size_t m_head = 0;      // start of the message
    size_t m_assembled = 0; // end of the bytes of the message
    size_t m_parse = 0;     // next frame
    uint8_t m_message_opcode = 0;
    bool m_message_ready = false;
    bool m_peer_closed = false; // TCP end of stream came
    bool m_drained = false;     // no complete message waits in m_rx

    Buffer m_tx;
    size_t m_tx_size = 0;
    PendingControl m_pong;
    PendingControl m_close;

    bool m_close_after_flush = false;
    bool m_failed = false;
    WSKeyText m_key{};
};

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_WEBSOCKET_CONNECTION_HPP
