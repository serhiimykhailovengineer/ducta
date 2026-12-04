/**
 * @file TCPTransport.hpp
 * @brief Private TCP transport of the Receiver and Sender nodes
 *
 * - TCPClientEndpoint connects to host:port, and connects again some frames after the
 *   connection is lost or fails;
 * - TCPServerEndpoint listens on a port and keeps one client; when the client goes away, it
 *   takes the next one;
 * - TCPTransport<Endpoint> moves bytes over the connection of an endpoint, without waiting.
 *   The bytes that the system cannot take at once wait in a buffer of DUCTA_TCP_BUFFER_BYTES
 *   and go in the next frames.
 */

#ifndef DUCTA_NETWORK_PRIVATE_TCP_TRANSPORT_HPP
#define DUCTA_NETWORK_PRIVATE_TCP_TRANSPORT_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Array.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/StringView.hpp"

#include "ducta/Network/Address.hpp"
#include "ducta/Network/TCPSocket.hpp"
#include "ducta/Network/Private/Transport.hpp"

#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Network {
namespace Private {

#if defined(DUCTA_USE_EMBEDDED_BACKEND)
/* Bytes of one read: all the free space of the inbox */
constexpr size_t kTCPReadBytes = DUCTA_RECEIVE_BUFFER_BYTES;
#else
constexpr size_t kTCPReadBytes = 4096;
#endif

/* Reads in one frame, so that a fast sender cannot keep the frame for a long time */
constexpr size_t kMaxTCPReadsPerFrame = 64;

/* Connects to a server and keeps the connection */
class TCPClientEndpoint
{
public:
    /* Resolve the host name */
    Expected<void, Error> init(StringView host, uint16_t port, uint32_t retry_frames)
    {
        auto server = Address::resolve(host, port);
        if (!server)
        {
            return Unexpected<Error>{server.error()};
        }
        m_server = *server;
        m_retry_frames = retry_frames;
        m_wait_frames = 0;
        m_state = State::Waiting;
        m_error_reported = false;
        m_socket.close();
        return {};
    }

    /* Start or check the connection */
    void poll(StringView name)
    {
        switch (m_state)
        {
        case State::Waiting:
            if (m_wait_frames > 0)
            {
                --m_wait_frames;
                return;
            }
            start(name);
            return;
        case State::Connecting:
            finish(name);
            return;
        case State::Connected:
            return;
        }
    }

    /* The connection, or nullptr if there is none */
    TCPSocket* connection() noexcept
    {
        return m_state == State::Connected ? &m_socket : nullptr;
    }

    bool is_connected() const noexcept
    {
        return m_state == State::Connected;
    }

    /* The connection is lost: connect again after the retry frames */
    void drop() noexcept
    {
        m_socket.close();
        m_state = State::Waiting;
        m_wait_frames = m_retry_frames;
    }

    void release() noexcept
    {
        m_socket.close();
        m_state = State::Waiting;
    }

    void describe(StringView name) const
    {
        auto const text = m_server.to_string();
        DUCTA_LOG_INFO("{}: connects to {}", name, StringView{text.data(), text.size()});
    }

private:
    enum class State
    {
        Waiting,
        Connecting,
        Connected
    };

    void start(StringView name)
    {
        auto started = m_socket.connect(m_server);
        if (!started)
        {
            fail(name, started.error());
            return;
        }
        m_state = *started ? State::Connected : State::Connecting;
        if (*started)
        {
            connected(name);
        }
    }

    void finish(StringView name)
    {
        auto done = m_socket.finish_connect();
        if (!done)
        {
            fail(name, done.error());
            return;
        }
        if (*done)
        {
            m_state = State::Connected;
            connected(name);
        }
    }

    void connected(StringView name)
    {
        m_error_reported = false;
        auto const text = m_server.to_string();
        DUCTA_LOG_INFO("{}: connected to {}", name, StringView{text.data(), text.size()});
    }

    void fail(StringView name, Error const& error)
    {
        if (!m_error_reported)
        {
            m_error_reported = true;
            auto const text = m_server.to_string();
            DUCTA_LOG_ERROR("{} {}: cannot connect ({}); the next errors are not logged until it connects", name,
                            StringView{text.data(), text.size()}, text_of(error));
        }
        drop();
    }

private:
    Address m_server;
    TCPSocket m_socket;
    State m_state = State::Waiting;
    uint32_t m_retry_frames = 0;
    uint32_t m_wait_frames = 0;
    bool m_error_reported = false;
};

/* Listens on a port and keeps one client */
class TCPServerEndpoint
{
public:
    /* Listen on the port */
    Expected<void, Error> init(uint16_t local_port)
    {
        m_client.close();
        auto listening = m_listener.listen(Address::any(local_port));
        if (!listening)
        {
            return listening;
        }

        auto const local = m_listener.local_address();
        auto const text = local ? local->to_string() : Address::Text{};
        m_local_text = text;
        return {};
    }

    /* Take a client if there is none */
    void poll(StringView name)
    {
        if (m_client.is_open())
        {
            return;
        }

        auto accepted = m_listener.accept(m_client);
        if (!accepted)
        {
            if (!m_error_reported)
            {
                m_error_reported = true;
                DUCTA_LOG_ERROR("{}: cannot accept a client ({})", name, text_of(accepted.error()));
            }
            return;
        }
        if (*accepted)
        {
            m_error_reported = false;
            DUCTA_LOG_INFO("{}: a client is connected", name);
        }
    }

    TCPSocket* connection() noexcept
    {
        return m_client.is_open() ? &m_client : nullptr;
    }

    bool is_connected() const noexcept
    {
        return m_client.is_open();
    }

    /* The connection is lost: wait for the next client */
    void drop() noexcept
    {
        m_client.close();
    }

    void release() noexcept
    {
        m_client.close();
        m_listener.close();
    }

    void describe(StringView name) const
    {
        DUCTA_LOG_INFO("{}: listens on {}", name, StringView{m_local_text.data(), m_local_text.size()});
    }

private:
    TCPSocket m_listener;
    TCPSocket m_client;
    Address::Text m_local_text;
    bool m_error_reported = false;
};

/* Moves bytes over the connection of an endpoint; it never waits */
template <class Endpoint>
class TCPTransport final : public Transport
{
public:
    Endpoint& endpoint() noexcept
    {
        return m_endpoint;
    }

    /* Clear the buffer; set the name for the log */
    void reset(StringView name) noexcept
    {
        m_name = name;
        m_tx_size = 0;
        m_drop_reported = false;
    }

    void poll() override
    {
        m_endpoint.poll(m_name);
        flush();
    }

    /* Keep the bytes to send; the bytes that do not fit or have no connection are dropped */
    void send(Span<uint8_t const> bytes, Link::Format) override
    {
        if (m_endpoint.connection() == nullptr)
        {
            report_drop(StringView{"there is no connection"});
            return;
        }
        if (bytes.size() > m_tx.size() - m_tx_size)
        {
            report_drop(StringView{"the send buffer is full"});
            return;
        }

        for (size_t i = 0; i < bytes.size(); ++i)
        {
            m_tx[m_tx_size + i] = bytes[i];
        }
        m_tx_size += bytes.size();
        m_drop_reported = false;
        flush();
    }

    bool connected() const noexcept override
    {
        return m_endpoint.is_connected();
    }

    /* All bytes that came in this frame become one piece of the inbox */
    void receive(Inbox& inbox) override
    {
        if (!inbox.can_add_piece())
        {
            return;
        }

        bool first = true;
        for (size_t i = 0; i < kMaxTCPReadsPerFrame; ++i)
        {
            Span<uint8_t> const space = inbox.space(1, kTCPReadBytes);
            if (space.empty())
            {
                return;
            }

            size_t const size = read(space);
            if (size == 0)
            {
                return;
            }
            inbox.commit(size, first);
            first = false;
            if (size < space.size())
            {
                return;
            }
        }
    }

    void discard() override
    {
        uint8_t buffer[64];
        for (size_t i = 0; i < kMaxTCPReadsPerFrame; ++i)
        {
            if (read(Span<uint8_t>{buffer, sizeof(buffer)}) < sizeof(buffer))
            {
                return;
            }
        }
    }

    void close() noexcept override
    {
        m_tx_size = 0;
        m_endpoint.release();
    }

private:
    /* Bytes read into buffer; 0 if none came or the connection is lost */
    size_t read(Span<uint8_t> buffer)
    {
        TCPSocket* const connection = m_endpoint.connection();
        if (connection == nullptr)
        {
            return 0;
        }

        auto received = connection->receive(buffer, Chrono::TimestampUS{0});
        if (!received)
        {
            lost(text_of(received.error()));
            return 0;
        }
        if (!*received)
        {
            return 0;
        }
        if (**received == 0)
        {
            lost(StringView{"the other side closed the connection"});
            return 0;
        }
        return **received;
    }

    void flush()
    {
        TCPSocket* const connection = m_endpoint.connection();
        if (connection == nullptr || m_tx_size == 0)
        {
            return;
        }

        size_t sent_total = 0;
        while (sent_total < m_tx_size)
        {
            auto sent = connection->send(Span<uint8_t const>{m_tx.data() + sent_total, m_tx_size - sent_total});
            if (!sent)
            {
                lost(text_of(sent.error()));
                return;
            }
            if (*sent == 0)
            {
                break;
            }
            sent_total += *sent;
        }

        for (size_t i = sent_total; i < m_tx_size; ++i)
        {
            m_tx[i - sent_total] = m_tx[i];
        }
        m_tx_size -= sent_total;
    }

    void lost(StringView reason)
    {
        DUCTA_LOG_WARNING("{}: the TCP connection is lost ({})", m_name, reason);
        m_tx_size = 0;
        m_endpoint.drop();
    }

    void report_drop(StringView reason)
    {
        if (!m_drop_reported)
        {
            m_drop_reported = true;
            DUCTA_LOG_WARNING("{}: bytes are dropped ({}); the next drops are not logged until bytes are accepted",
                              m_name, reason);
        }
    }

private:
    Endpoint m_endpoint;
    StringView m_name;
    Array<uint8_t, DUCTA_TCP_BUFFER_BYTES> m_tx{};
    size_t m_tx_size = 0;
    bool m_drop_reported = false;
};

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_TCP_TRANSPORT_HPP
