/**
 * @file WSTransport.hpp
 * @brief Private WebSocket transports of the Receiver and Sender nodes
 *
 * - WSClientTransport connects to host:port (TCPClientEndpoint: connects again after
 *   retry_frames frames) and does the handshake;
 * - WSServerTransport listens on a port and keeps up to DUCTA_MAX_WS_CLIENTS clients. A message
 *   that the server sends goes to all open clients; the messages of all clients come to the
 *   inbox. When all places are used, a new client waits until a place is free.
 */

#ifndef DUCTA_NETWORK_PRIVATE_WEBSOCKET_WS_TRANSPORT_HPP
#define DUCTA_NETWORK_PRIVATE_WEBSOCKET_WS_TRANSPORT_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/StringView.hpp"

#include "ducta/Network/Address.hpp"
#include "ducta/Network/TCPSocket.hpp"
#include "ducta/Network/Private/TCPTransport.hpp"
#include "ducta/Network/Private/Transport.hpp"
#include "ducta/Network/Private/WebSocket/Connection.hpp"

#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Network {
namespace Private {

class WSClientTransport final : public Transport
{
public:
    Expected<void, Error> open(WSSettings const& settings, uint32_t retry_frames)
    {
        m_settings = settings;
        m_drop_reported = false;
        m_ws.stop();
        auto ready = m_endpoint.init(settings.host, settings.port, retry_frames);
        if (ready)
        {
            m_endpoint.describe(settings.name);
        }
        return ready;
    }

    void poll() override
    {
        m_endpoint.poll(m_settings.name);
        TCPSocket* const connection = m_endpoint.connection();
        if (connection != nullptr && !m_ws.is_active())
        {
            m_ws.start(*connection, WSConnection::Role::Client, m_settings);
        }
        if (m_ws.is_active() && !m_ws.poll())
        {
            m_ws.stop();
            m_endpoint.drop();
        }
    }

    void receive(Inbox& inbox) override
    {
        m_ws.receive(&inbox);
    }

    void discard() override
    {
        m_ws.receive(nullptr);
    }

    void send(Span<uint8_t const> bytes, Link::Format format) override
    {
        if (!m_ws.is_open())
        {
            report_drop(StringView{"the WebSocket connection is not open"});
            return;
        }
        if (!m_ws.send(bytes, {}, format == Link::Format::Text))
        {
            report_drop(StringView{"the send buffer is full"});
            return;
        }
        m_drop_reported = false;
    }

    bool connected() const noexcept override
    {
        return m_ws.is_open();
    }

    void close() noexcept override
    {
        m_ws.close_gracefully();
        m_endpoint.release();
    }

private:
    void report_drop(StringView reason)
    {
        if (!m_drop_reported)
        {
            m_drop_reported = true;
            DUCTA_LOG_WARNING("{}: a WebSocket message is dropped ({}); the next drops are not logged until a "
                              "message goes",
                              m_settings.name, reason);
        }
    }

private:
    TCPClientEndpoint m_endpoint;
    WSConnection m_ws;
    WSSettings m_settings;
    bool m_drop_reported = false;
};

class WSServerTransport final : public Transport
{
public:
    Expected<void, Error> open(uint16_t local_port, WSSettings const& settings)
    {
        m_settings = settings;
        m_drop_reported = false;
        m_accept_error_reported = false;
        for (Client& client : m_clients)
        {
            client.ws.stop();
            client.socket.close();
        }

        auto listening = m_listener.listen(Address::any(local_port));
        if (!listening)
        {
            return listening;
        }

        auto const local = m_listener.local_address();
        auto const text = local ? local->to_string() : Address::Text{};
        DUCTA_LOG_INFO("{}: WebSocket server on {} (at most {} clients)", m_settings.name,
                       StringView{text.data(), text.size()}, static_cast<unsigned>(DUCTA_MAX_WS_CLIENTS));
        return {};
    }

    void poll() override
    {
        accept_clients();
        for (Client& client : m_clients)
        {
            if (client.ws.is_active() && !client.ws.poll())
            {
                client.ws.stop();
                client.socket.close();
                DUCTA_LOG_INFO("{}: a WebSocket client is gone", m_settings.name);
            }
        }
    }

    /* The first client changes in each call, so that a busy client cannot fill the inbox of
     * every frame before the others */
    void receive(Inbox& inbox) override
    {
        size_t const count = DUCTA_MAX_WS_CLIENTS;
        for (size_t i = 0; i < count; ++i)
        {
            m_clients[(m_first + i) % count].ws.receive(&inbox);
        }
        m_first = (m_first + 1) % count;
    }

    void discard() override
    {
        for (Client& client : m_clients)
        {
            client.ws.receive(nullptr);
        }
    }

    /* The message goes to all open clients */
    void send(Span<uint8_t const> bytes, Link::Format format) override
    {
        bool any = false;
        bool all = true;
        for (Client& client : m_clients)
        {
            if (client.ws.is_open())
            {
                any = true;
                all = client.ws.send(bytes, {}, format == Link::Format::Text) && all;
            }
        }
        if (!any)
        {
            report_drop(StringView{"no WebSocket client is connected"});
        }
        else if (!all)
        {
            report_drop(StringView{"the send buffer of a client is full"});
        }
        else
        {
            m_drop_reported = false;
        }
    }

    bool connected() const noexcept override
    {
        for (Client const& client : m_clients)
        {
            if (client.ws.is_open())
            {
                return true;
            }
        }
        return false;
    }

    void close() noexcept override
    {
        for (Client& client : m_clients)
        {
            client.ws.close_gracefully();
            client.socket.close();
        }
        m_listener.close();
    }

private:
    struct Client
    {
        TCPSocket socket;
        WSConnection ws;
    };

    void accept_clients()
    {
        if (!m_listener.is_open())
        {
            return;
        }
        for (Client& client : m_clients)
        {
            if (client.ws.is_active())
            {
                continue;
            }
            auto accepted = m_listener.accept(client.socket);
            if (!accepted)
            {
                if (!m_accept_error_reported)
                {
                    m_accept_error_reported = true;
                    DUCTA_LOG_ERROR("{}: cannot accept a client ({})", m_settings.name, text_of(accepted.error()));
                }
                return;
            }
            if (!*accepted)
            {
                return;
            }
            m_accept_error_reported = false;
            client.ws.start(client.socket, WSConnection::Role::Server, m_settings);
            DUCTA_LOG_INFO("{}: a WebSocket client is connected", m_settings.name);
        }
    }

    void report_drop(StringView reason)
    {
        if (!m_drop_reported)
        {
            m_drop_reported = true;
            DUCTA_LOG_WARNING("{}: a WebSocket message is dropped ({}); the next drops are not logged until a "
                              "message goes",
                              m_settings.name, reason);
        }
    }

private:
    TCPSocket m_listener;
    Client m_clients[DUCTA_MAX_WS_CLIENTS];
    size_t m_first = 0;
    WSSettings m_settings;
    bool m_drop_reported = false;
    bool m_accept_error_reported = false;
};

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_WEBSOCKET_WS_TRANSPORT_HPP
