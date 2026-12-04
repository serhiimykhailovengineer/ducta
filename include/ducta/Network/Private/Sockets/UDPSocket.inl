/**
 * @file UDPSocket.inl
 * @brief UDPSocket on BSD sockets and Winsock
 */

#ifndef DUCTA_NETWORK_SOCKETS_UDP_SOCKET_INL
#define DUCTA_NETWORK_SOCKETS_UDP_SOCKET_INL

#include "ducta/Network/UDPSocket.hpp"

#include "ducta/Network/Private/Sockets/Socket.hpp"

namespace ducta {
namespace Network {

inline UDPSocket::~UDPSocket()
{
    close();
}

inline Expected<void, Error> UDPSocket::open()
{
    close();

    if (!Private::start_sockets())
    {
        return Unexpected<Error>{Private::make_error("socket: the sockets did not start")};
    }

    m_handle.socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (m_handle.socket == Private::kInvalidSocket)
    {
        return Unexpected<Error>{Private::socket_error("socket", Private::last_error())};
    }

    if (!Private::set_non_blocking(m_handle.socket))
    {
        int const error = Private::last_error();
        close();
        return Unexpected<Error>{Private::socket_error("non-blocking mode", error)};
    }

    Private::ignore_udp_reset(m_handle.socket);
    return {};
}

inline Expected<void, Error> UDPSocket::bind(Address const& local)
{
    if (!local.valid())
    {
        return Unexpected<Error>{Private::make_error("bind: the address is not valid")};
    }

    if (!is_open())
    {
        auto opened = open();
        if (!opened)
        {
            return opened;
        }
    }

    sockaddr_in const native = Private::to_native(local);
    if (::bind(m_handle.socket, reinterpret_cast<sockaddr const*>(&native), sizeof(native)) != 0)
    {
        return Unexpected<Error>{Private::socket_error("bind", Private::last_error())};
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

    sockaddr_in const native = Private::to_native(destination);
    for (;;)
    {
        auto const sent = ::sendto(m_handle.socket, reinterpret_cast<char const*>(data.data()),
                                   static_cast<Private::IoLength>(data.size()), 0,
                                   reinterpret_cast<sockaddr const*>(&native), sizeof(native));
        if (sent >= 0)
        {
            return static_cast<size_t>(sent);
        }

        int const error = Private::last_error();
        if (!Private::is_interrupted(error))
        {
            return Unexpected<Error>{Private::socket_error("sendto", error)};
        }
    }
}

inline Expected<Optional<size_t>, Error> UDPSocket::receive_from(Span<uint8_t> buffer, Address& sender,
                                                                 Chrono::TimestampUS timeout)
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("recvfrom: the socket is not open")};
    }

    int const milliseconds = Private::timeout_milliseconds(timeout);
    int ready = 0;
    do
    {
        ready = Private::wait_readable(m_handle.socket, milliseconds);
    } while (ready < 0 && Private::is_interrupted(Private::last_error()));

    if (ready < 0)
    {
        return Unexpected<Error>{Private::socket_error("wait", Private::last_error())};
    }
    if (ready == 0)
    {
        return Optional<size_t>{};
    }

    for (;;)
    {
        sockaddr_in from{};
        Private::SocketLength from_size = sizeof(from);
        auto const received = ::recvfrom(m_handle.socket, reinterpret_cast<char*>(buffer.data()),
                                         static_cast<Private::IoLength>(buffer.size()), 0,
                                         reinterpret_cast<sockaddr*>(&from), &from_size);
        if (received >= 0)
        {
            sender = Private::from_native(from);
            return Optional<size_t>{static_cast<size_t>(received)};
        }

        int const error = Private::last_error();
        if (Private::is_would_block(error))
        {
            return Optional<size_t>{};
        }
#if DUCTA_NETWORK_BACKEND == DUCTA_NETWORK_BACKEND_WINSOCK
        if (error == WSAEMSGSIZE)
        {
            /* Windows: the datagram was larger than the buffer, the buffer has its start */
            sender = Private::from_native(from);
            return Optional<size_t>{buffer.size()};
        }
#endif
        if (!Private::is_interrupted(error))
        {
            return Unexpected<Error>{Private::socket_error("recvfrom", error)};
        }
    }
}

inline Expected<Address, Error> UDPSocket::local_address() const
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("getsockname: the socket is not open")};
    }

    sockaddr_in local{};
    Private::SocketLength size = sizeof(local);
    if (::getsockname(m_handle.socket, reinterpret_cast<sockaddr*>(&local), &size) != 0)
    {
        return Unexpected<Error>{Private::socket_error("getsockname", Private::last_error())};
    }
    return Private::from_native(local);
}

inline bool UDPSocket::is_open() const noexcept
{
    return m_handle.socket != Private::kInvalidSocket;
}

inline void UDPSocket::close() noexcept
{
    Private::close_socket(m_handle.socket);
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_SOCKETS_UDP_SOCKET_INL
