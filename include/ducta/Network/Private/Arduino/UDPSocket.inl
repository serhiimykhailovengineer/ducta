/**
 * @file UDPSocket.inl
 * @brief UDPSocket on Arduino WiFiUDP
 *
 * WiFiUDP has no error codes: a failed call gives a short error text. receive_from() checks
 * for a datagram each millisecond until the timeout (delay() lets the WiFi stack work).
 */

#ifndef DUCTA_NETWORK_ARDUINO_UDP_SOCKET_INL
#define DUCTA_NETWORK_ARDUINO_UDP_SOCKET_INL

#include "ducta/Network/UDPSocket.hpp"

#include "ducta/Network/Private/Arduino/Socket.hpp"

namespace ducta {
namespace Network {

inline UDPSocket::~UDPSocket()
{
    close();
}

inline Expected<void, Error> UDPSocket::open()
{
    close();
    m_handle.open = true;
    return {};
}

inline Expected<void, Error> UDPSocket::bind(Address const& local)
{
    if (!local.valid())
    {
        return Unexpected<Error>{Private::make_error("bind: the address is not valid")};
    }

    m_handle.open = true;
    if (m_handle.udp.begin(local.port()) != 1)
    {
        return Unexpected<Error>{Private::make_error("bind", "WiFiUDP::begin failed")};
    }
    return {};
}

inline Expected<size_t, Error> UDPSocket::send_to(Span<uint8_t const> data, Address const& destination)
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("sendto: the socket is not open")};
    }
    if (!destination.valid())
    {
        return Unexpected<Error>{Private::make_error("sendto: the address is not valid")};
    }

    if (m_handle.udp.beginPacket(Private::to_native(destination), destination.port()) != 1)
    {
        return Unexpected<Error>{Private::make_error("sendto", "WiFiUDP::beginPacket failed")};
    }
    if (m_handle.udp.write(data.data(), data.size()) != data.size())
    {
        return Unexpected<Error>{Private::make_error("sendto", "no memory for the datagram")};
    }
    if (m_handle.udp.endPacket() != 1)
    {
        return Unexpected<Error>{Private::make_error("sendto", "WiFiUDP::endPacket failed")};
    }
    return data.size();
}

inline Expected<Optional<size_t>, Error> UDPSocket::receive_from(Span<uint8_t> buffer, Address& sender,
                                                                 Chrono::TimestampUS timeout)
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("recvfrom: the socket is not open")};
    }

    unsigned long const milliseconds = static_cast<unsigned long>(Private::timeout_milliseconds(timeout));
    unsigned long const start = millis();
    for (;;)
    {
        int const size = m_handle.udp.parsePacket();
        if (size > 0)
        {
            int const received = m_handle.udp.read(buffer.data(), buffer.size());
            sender = Address{Private::octets_of(m_handle.udp.remoteIP()), m_handle.udp.remotePort()};
            return Optional<size_t>{static_cast<size_t>(received > 0 ? received : 0)};
        }
        if (millis() - start >= milliseconds)
        {
            return Optional<size_t>{};
        }
        delay(1);
    }
}

inline Expected<Address, Error> UDPSocket::local_address() const
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("local address: the socket is not open")};
    }
#if defined(ARDUINO_ARCH_ESP8266)
    return Address{Private::octets_of(WiFi.localIP()), m_handle.udp.localPort()};
#else
    return Unexpected<Error>{Private::make_error("local address: not supported by this WiFiUDP")};
#endif
}

inline bool UDPSocket::is_open() const noexcept
{
    return m_handle.open;
}

inline void UDPSocket::close() noexcept
{
    if (m_handle.open)
    {
        m_handle.udp.stop();
        m_handle.open = false;
    }
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_ARDUINO_UDP_SOCKET_INL
