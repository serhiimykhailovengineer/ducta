/**
 * @file TCPSocket.inl
 * @brief TCPSocket on BSD sockets and Winsock
 */

#ifndef DUCTA_NETWORK_SOCKETS_TCP_SOCKET_INL
#define DUCTA_NETWORK_SOCKETS_TCP_SOCKET_INL

#include "ducta/Network/TCPSocket.hpp"

#include "ducta/Network/Private/Sockets/Socket.hpp"

namespace ducta {
namespace Network {

namespace Private {

/* A new non-blocking TCP socket in the handle */
inline Expected<void, Error> open_tcp(TCPHandle& handle)
{
    if (!start_sockets())
    {
        return Unexpected<Error>{make_error("socket: the sockets did not start")};
    }

    handle.socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (handle.socket == kInvalidSocket)
    {
        return Unexpected<Error>{socket_error("socket", last_error())};
    }

    if (!set_non_blocking(handle.socket))
    {
        int const error = last_error();
        close_socket(handle.socket);
        return Unexpected<Error>{socket_error("non-blocking mode", error)};
    }

    prepare_tcp_socket(handle.socket);
    return {};
}

} // namespace Private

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

    auto opened = Private::open_tcp(m_handle);
    if (!opened)
    {
        return Unexpected<Error>{opened.error()};
    }

    sockaddr_in const native = Private::to_native(server);
    for (;;)
    {
        if (::connect(m_handle.socket, reinterpret_cast<sockaddr const*>(&native), sizeof(native)) == 0)
        {
            return true;
        }

        int const error = Private::last_error();
        if (Private::is_in_progress(error) || Private::is_would_block(error))
        {
            return false;
        }
        if (!Private::is_interrupted(error))
        {
            close();
            return Unexpected<Error>{Private::socket_error("connect", error)};
        }
    }
}

inline Expected<bool, Error> TCPSocket::finish_connect()
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("connect: the socket is not open")};
    }

    int const ready = Private::wait_writable(m_handle.socket, 0);
    if (ready < 0)
    {
        return Unexpected<Error>{Private::socket_error("wait", Private::last_error())};
    }
    if (ready == 0)
    {
        return false;
    }

    int status = 0;
    Private::SocketLength size = sizeof(status);
    if (::getsockopt(m_handle.socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&status), &size) != 0)
    {
        return Unexpected<Error>{Private::socket_error("getsockopt", Private::last_error())};
    }
    if (status != 0)
    {
        return Unexpected<Error>{Private::socket_error("connect", status)};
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

    auto opened = Private::open_tcp(m_handle);
    if (!opened)
    {
        return opened;
    }
    Private::allow_address_reuse(m_handle.socket);

    sockaddr_in const native = Private::to_native(local);
    if (::bind(m_handle.socket, reinterpret_cast<sockaddr const*>(&native), sizeof(native)) != 0)
    {
        int const error = Private::last_error();
        close();
        return Unexpected<Error>{Private::socket_error("bind", error)};
    }
    if (::listen(m_handle.socket, 1) != 0)
    {
        int const error = Private::last_error();
        close();
        return Unexpected<Error>{Private::socket_error("listen", error)};
    }
    return {};
}

inline Expected<bool, Error> TCPSocket::accept(TCPSocket& client)
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("accept: the socket is not open")};
    }

    for (;;)
    {
        Private::NativeSocket const accepted = ::accept(m_handle.socket, nullptr, nullptr);
        if (accepted == Private::kInvalidSocket)
        {
            int const error = Private::last_error();
            if (Private::is_would_block(error))
            {
                return false;
            }
            if (!Private::is_interrupted(error))
            {
                return Unexpected<Error>{Private::socket_error("accept", error)};
            }
            continue;
        }

        client.close();
        client.m_handle.socket = accepted;
        if (!Private::set_non_blocking(accepted))
        {
            int const error = Private::last_error();
            client.close();
            return Unexpected<Error>{Private::socket_error("non-blocking mode", error)};
        }
        Private::prepare_tcp_socket(accepted);
        return true;
    }
}

inline Expected<size_t, Error> TCPSocket::send(Span<uint8_t const> data)
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("send: the socket is not open")};
    }

    for (;;)
    {
        auto const sent = ::send(m_handle.socket, reinterpret_cast<char const*>(data.data()),
                                 static_cast<Private::IoLength>(data.size()), Private::kSendFlags);
        if (sent >= 0)
        {
            return static_cast<size_t>(sent);
        }

        int const error = Private::last_error();
        if (Private::is_would_block(error))
        {
            return static_cast<size_t>(0);
        }
        if (!Private::is_interrupted(error))
        {
            return Unexpected<Error>{Private::socket_error("send", error)};
        }
    }
}

inline Expected<Optional<size_t>, Error> TCPSocket::receive(Span<uint8_t> buffer, Chrono::TimestampUS timeout)
{
    if (!is_open())
    {
        return Unexpected<Error>{Private::make_error("recv: the socket is not open")};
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
        auto const received = ::recv(m_handle.socket, reinterpret_cast<char*>(buffer.data()),
                                     static_cast<Private::IoLength>(buffer.size()), 0);
        if (received >= 0)
        {
            return Optional<size_t>{static_cast<size_t>(received)};
        }

        int const error = Private::last_error();
        if (Private::is_would_block(error))
        {
            return Optional<size_t>{};
        }
        if (!Private::is_interrupted(error))
        {
            return Unexpected<Error>{Private::socket_error("recv", error)};
        }
    }
}

inline Expected<Address, Error> TCPSocket::local_address() const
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

inline bool TCPSocket::is_open() const noexcept
{
    return m_handle.socket != Private::kInvalidSocket;
}

inline void TCPSocket::close() noexcept
{
    Private::close_socket(m_handle.socket);
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_SOCKETS_TCP_SOCKET_INL
