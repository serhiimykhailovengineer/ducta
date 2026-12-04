/**
 * @file TCPSocket.inl
 * @brief TCPSocket on Arduino WiFiClient and WiFiServer
 *
 * WiFiClient::connect() waits until the connection is ready or has failed, thus connect()
 * gives its result at once. WiFiClient has no error codes: a failed call gives a short text.
 */

#ifndef DUCTA_NETWORK_ARDUINO_TCP_SOCKET_INL
#define DUCTA_NETWORK_ARDUINO_TCP_SOCKET_INL

#include "ducta/Network/TCPSocket.hpp"

#include "ducta/Network/Private/Arduino/Socket.hpp"

namespace ducta {
namespace Network {

inline TCPSocket::~TCPSocket()
{
    close();
}

inline Expected<bool, Error> TCPSocket::connect(Address const& server)
{
    close();
    if (!server.valid())
    {
        return Unexpected<Error>{Private::make_error("connect: the address is not valid")};
    }

    if (m_handle.client.connect(Private::to_native(server), server.port()) != 1)
    {
        return Unexpected<Error>{Private::make_error("connect", "WiFiClient::connect failed")};
    }
    m_handle.connection_open = true;
    return true;
}

inline Expected<bool, Error> TCPSocket::finish_connect()
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("connect: the socket is not open")};
    }
    return true;
}

inline Expected<void, Error> TCPSocket::listen(Address const& local)
{
    close();
    if (!local.valid())
    {
        return Unexpected<Error>{Private::make_error("listen: the address is not valid")};
    }

    m_handle.server = new WiFiServer(local.port());
    m_handle.server->begin();
    return {};
}

inline Expected<bool, Error> TCPSocket::accept(TCPSocket& client)
{
    if (m_handle.server == nullptr)
    {
        return Unexpected<Error>{Private::make_error("accept: the socket does not listen")};
    }

    WiFiClient waiting = m_handle.server->accept();
    if (!waiting)
    {
        return false;
    }

    client.close();
    client.m_handle.client = waiting;
    client.m_handle.connection_open = true;
    return true;
}

inline Expected<size_t, Error> TCPSocket::send(Span<uint8_t const> data)
{
    if (!is_open() || !m_handle.client.connected())
    {
        return Unexpected<Error>{Private::make_error("send", "the connection is closed")};
    }

    size_t const room = static_cast<size_t>(m_handle.client.availableForWrite());
    size_t const size = data.size() < room ? data.size() : room;
    if (size == 0)
    {
        return static_cast<size_t>(0);
    }
    return static_cast<size_t>(m_handle.client.write(data.data(), size));
}

inline Expected<Optional<size_t>, Error> TCPSocket::receive(Span<uint8_t> buffer, Chrono::TimestampUS timeout)
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("recv: the socket is not open")};
    }

    unsigned long const milliseconds = static_cast<unsigned long>(Private::timeout_milliseconds(timeout));
    unsigned long const start = millis();
    for (;;)
    {
        if (m_handle.client.available() > 0)
        {
            int const received = m_handle.client.read(buffer.data(), buffer.size());
            return Optional<size_t>{static_cast<size_t>(received > 0 ? received : 0)};
        }
        if (!m_handle.client.connected())
        {
            return Optional<size_t>{0};
        }
        if (millis() - start >= milliseconds)
        {
            return Optional<size_t>{};
        }
        delay(1);
    }
}

inline Expected<Address, Error> TCPSocket::local_address() const
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("local address: the socket is not open")};
    }
#if defined(ARDUINO_ARCH_ESP8266)
    if (m_handle.server == nullptr)
    {
        return Address{Private::octets_of(WiFi.localIP()), const_cast<WiFiClient&>(m_handle.client).localPort()};
    }
#endif
    return Unexpected<Error>{Private::make_error("local address: not supported by this WiFi library")};
}

inline bool TCPSocket::is_open() const noexcept
{
    return m_handle.connection_open || m_handle.server != nullptr;
}

inline void TCPSocket::close() noexcept
{
    if (m_handle.connection_open)
    {
        m_handle.client.stop();
        m_handle.connection_open = false;
    }
    if (m_handle.server != nullptr)
    {
        m_handle.server->stop();
        delete m_handle.server;
        m_handle.server = nullptr;
    }
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_ARDUINO_TCP_SOCKET_INL
