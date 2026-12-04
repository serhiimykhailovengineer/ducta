/**
 * @file Socket.hpp
 * @brief Private layer over BSD sockets (POSIX, lwIP) and Winsock 2
 *
 * The two APIs are almost the same; this file hides the differences (socket type, close,
 * non-blocking mode, error codes, start of Winsock).
 */

#ifndef DUCTA_NETWORK_PRIVATE_SOCKETS_SOCKET_HPP
#define DUCTA_NETWORK_PRIVATE_SOCKETS_SOCKET_HPP

#if DUCTA_NETWORK_BACKEND == DUCTA_NETWORK_BACKEND_WINSOCK
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#if defined(ESP_PLATFORM) && defined(ARDUINO)
/* Arduino-ESP32: IPAddress.h declares INADDR_NONE, which lwIP defines as a macro; thus
 * Arduino.h must come before the lwIP headers */
#include <Arduino.h>
#endif
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#if defined(ESP_PLATFORM)
#include <sys/select.h>
#else
#include <poll.h>
#endif
#include <cerrno>
#include <cstring>
#endif

#include "ducta/Core/Algorithms/Format.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/StringView.hpp"
#include "ducta/Network/Address.hpp"
#include "ducta/Network/Private/Error.hpp"

namespace ducta {
namespace Network {
namespace Private {

#if DUCTA_NETWORK_BACKEND == DUCTA_NETWORK_BACKEND_WINSOCK

using NativeSocket = SOCKET;
using SocketLength = int;
using IoLength = int;
constexpr NativeSocket kInvalidSocket = INVALID_SOCKET;

inline int last_error() noexcept
{
    return ::WSAGetLastError();
}

inline bool is_interrupted(int error) noexcept
{
    return error == WSAEINTR;
}

inline bool is_would_block(int error) noexcept
{
    return error == WSAEWOULDBLOCK;
}

inline bool is_in_progress(int error) noexcept
{
    return error == WSAEWOULDBLOCK;
}

inline Error socket_error(StringView operation, int error)
{
    char text[128] = {};
    DWORD const length = ::FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                                          static_cast<DWORD>(error), 0, text, sizeof(text), nullptr);
    size_t size = length;
    while (size > 0 && (text[size - 1] == '\r' || text[size - 1] == '\n' || text[size - 1] == '.'))
    {
        --size;
    }
    if (size == 0)
    {
        Error result;
        format_to(result.message, "{}: error {}", operation, error);
        return result;
    }
    return make_error(operation, StringView{text, size});
}

/* Winsock must start before the first socket; it stops at the end of the program */
inline bool start_sockets() noexcept
{
    struct Winsock
    {
        bool started = false;
        Winsock() noexcept
        {
            WSADATA data;
            started = ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
        }
        ~Winsock()
        {
            if (started)
            {
                ::WSACleanup();
            }
        }
    };
    static Winsock const winsock;
    return winsock.started;
}

inline void close_socket(NativeSocket& socket) noexcept
{
    if (socket != kInvalidSocket)
    {
        ::closesocket(socket);
        socket = kInvalidSocket;
    }
}

inline bool set_non_blocking(NativeSocket socket) noexcept
{
    u_long mode = 1;
    return ::ioctlsocket(socket, FIONBIO, &mode) == 0;
}

/*
 * Windows reports an ICMP "port unreachable" of an earlier sendto as an error (WSAECONNRESET)
 * of the next recvfrom of a UDP socket; other systems do not. Switch it off.
 */
inline void ignore_udp_reset(NativeSocket socket) noexcept
{
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
    BOOL report = FALSE;
    DWORD returned = 0;
    ::WSAIoctl(socket, SIO_UDP_CONNRESET, &report, sizeof(report), nullptr, 0, &returned, nullptr, nullptr);
}

/* 1: the socket can be read, 0: timeout, -1: error */
inline int wait_readable(NativeSocket socket, int milliseconds) noexcept
{
    WSAPOLLFD descriptor{};
    descriptor.fd = socket;
    descriptor.events = POLLRDNORM;
    int const ready = ::WSAPoll(&descriptor, 1, milliseconds);
    return ready > 0 ? 1 : ready;
}

/* 1: the socket can be written (or the connection has finished), 0: timeout, -1: error */
inline int wait_writable(NativeSocket socket, int milliseconds) noexcept
{
    WSAPOLLFD descriptor{};
    descriptor.fd = socket;
    descriptor.events = POLLWRNORM;
    int const ready = ::WSAPoll(&descriptor, 1, milliseconds);
    return ready > 0 ? 1 : ready;
}

/* Winsock does not raise SIGPIPE and SO_REUSEADDR would allow to steal a port: nothing to do */
inline void prepare_tcp_socket(NativeSocket) noexcept
{
}

inline void allow_address_reuse(NativeSocket) noexcept
{
}

constexpr int kSendFlags = 0;

#else

using NativeSocket = int;
using SocketLength = socklen_t;
using IoLength = size_t;
constexpr NativeSocket kInvalidSocket = -1;

inline int last_error() noexcept
{
    return errno;
}

inline bool is_interrupted(int error) noexcept
{
    return error == EINTR;
}

inline bool is_would_block(int error) noexcept
{
    return error == EAGAIN || error == EWOULDBLOCK;
}

inline bool is_in_progress(int error) noexcept
{
    return error == EINPROGRESS;
}

inline Error socket_error(StringView operation, int error)
{
    return make_error(operation, StringView{std::strerror(error)});
}

inline bool start_sockets() noexcept
{
    return true;
}

inline void close_socket(NativeSocket& socket) noexcept
{
    if (socket != kInvalidSocket)
    {
        ::close(socket);
        socket = kInvalidSocket;
    }
}

inline void ignore_udp_reset(NativeSocket) noexcept
{
}

inline bool set_non_blocking(NativeSocket socket) noexcept
{
    int const flags = ::fcntl(socket, F_GETFL, 0);
    return flags >= 0 && ::fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0;
}

/* 1: the socket can be read, 0: timeout, -1: error */
inline int wait_readable(NativeSocket socket, int milliseconds) noexcept
{
#if defined(ESP_PLATFORM)
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(socket, &readable);
    timeval timeout{};
    timeout.tv_sec = milliseconds / 1000;
    timeout.tv_usec = (milliseconds % 1000) * 1000;
    int const ready = ::select(socket + 1, &readable, nullptr, nullptr, &timeout);
#else
    pollfd descriptor{};
    descriptor.fd = socket;
    descriptor.events = POLLIN;
    int const ready = ::poll(&descriptor, 1, milliseconds);
#endif
    return ready > 0 ? 1 : ready;
}

/* 1: the socket can be written (or the connection has finished), 0: timeout, -1: error */
inline int wait_writable(NativeSocket socket, int milliseconds) noexcept
{
#if defined(ESP_PLATFORM)
    fd_set writable;
    FD_ZERO(&writable);
    FD_SET(socket, &writable);
    timeval timeout{};
    timeout.tv_sec = milliseconds / 1000;
    timeout.tv_usec = (milliseconds % 1000) * 1000;
    int const ready = ::select(socket + 1, nullptr, &writable, nullptr, &timeout);
#else
    pollfd descriptor{};
    descriptor.fd = socket;
    descriptor.events = POLLOUT;
    int const ready = ::poll(&descriptor, 1, milliseconds);
#endif
    return ready > 0 ? 1 : ready;
}

/* A write to a closed connection must give an error, not the signal SIGPIPE */
inline void prepare_tcp_socket(NativeSocket socket) noexcept
{
#if defined(SO_NOSIGPIPE)
    int const enable = 1;
    ::setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enable, sizeof(enable));
#else
    (void)socket;
#endif
}

inline void allow_address_reuse(NativeSocket socket) noexcept
{
    int const enable = 1;
    ::setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
}

#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

#endif

/* State of a UDP socket */
struct UDPHandle
{
    NativeSocket socket = kInvalidSocket;
};

/* State of a TCP socket */
struct TCPHandle
{
    NativeSocket socket = kInvalidSocket;
};

inline sockaddr_in to_native(Address const& address) noexcept
{
    sockaddr_in native{};
    native.sin_family = AF_INET;
    native.sin_port = htons(address.port());
    auto const& octets = address.octets();
    uint8_t* bytes = reinterpret_cast<uint8_t*>(&native.sin_addr);
    for (size_t i = 0; i < 4; ++i)
    {
        bytes[i] = octets[i];
    }
    return native;
}

inline Address from_native(sockaddr_in const& native) noexcept
{
    if (native.sin_family != AF_INET)
    {
        return Address{};
    }
    Address::Octets octets{};
    uint8_t const* bytes = reinterpret_cast<uint8_t const*>(&native.sin_addr);
    for (size_t i = 0; i < 4; ++i)
    {
        octets[i] = bytes[i];
    }
    return Address{octets, ntohs(native.sin_port)};
}

/* IPv4 address of a host name (blocks while the name is resolved) */
inline Expected<Address::Octets, Error> resolve_host(char const* name)
{
    if (!start_sockets())
    {
        return Unexpected<Error>{make_error("resolve: the sockets did not start")};
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    addrinfo* results = nullptr;
    int const status = ::getaddrinfo(name, nullptr, &hints, &results);
    if (status != 0 || results == nullptr)
    {
        Error error;
        format_to(error.message, "resolve '{}': no IPv4 address (error {})", StringView{name}, status);
        return Unexpected<Error>{error};
    }

    Address const address = from_native(*reinterpret_cast<sockaddr_in const*>(results->ai_addr));
    ::freeaddrinfo(results);
    return address.octets();
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_SOCKETS_SOCKET_HPP
