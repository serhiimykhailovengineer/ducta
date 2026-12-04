/**
 * @file UDPSocket.hpp
 * @brief Non-blocking UDP socket (IPv4)
 *
 *     UDPSocket socket;
 *     socket.open();
 *     socket.send_to(bytes, destination);
 *
 * Functions do not block, except receive_from(), which waits up to its timeout.
 * Functions do not throw: errors come back as Error.
 *
 * The socket works on BSD sockets, Winsock and Arduino WiFiUDP (see Private/Backend.hpp).
 * A socket cannot be copied or moved.
 */

#ifndef DUCTA_NETWORK_UDP_SOCKET_HPP
#define DUCTA_NETWORK_UDP_SOCKET_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Optional.hpp"
#include "ducta/Core/Types/Span.hpp"

#include "ducta/Chrono/Chrono.hpp"

#include "ducta/Network/Address.hpp"
#include "ducta/Network/Private/Backend.hpp"

namespace ducta {
namespace Network {

class UDPSocket
{
public:
    UDPSocket() = default;
    ~UDPSocket();

    UDPSocket(UDPSocket const&) = delete;
    UDPSocket& operator=(UDPSocket const&) = delete;
    UDPSocket(UDPSocket&&) = delete;
    UDPSocket& operator=(UDPSocket&&) = delete;

    /*
     * @brief Open the socket (close the open socket first)
     */
    Expected<void, Error> open();

    /*
     * @brief Bind the socket to a local address (port 0: the system selects a port)
     *
     * Opens the socket if it is not open. The Arduino backend binds to all interfaces and
     * uses only the port of the address.
     */
    Expected<void, Error> bind(Address const& local);

    /*
     * @brief Send one datagram
     * @return The number of bytes sent. The socket does not wait: if the system cannot
     *         send now, the result is an error and the datagram is not sent.
     */
    Expected<size_t, Error> send_to(Span<uint8_t const> data, Address const& destination);

    /*
     * @brief Receive one datagram
     * @param buffer Buffer for the datagram. The bytes that do not fit are lost.
     * @param sender Gets the address of the sender
     * @param timeout Longest time to wait; zero does not wait
     * @return The number of bytes in buffer, or no value if no datagram came in the time
     */
    Expected<Optional<size_t>, Error> receive_from(Span<uint8_t> buffer, Address& sender,
                                                   Chrono::TimestampUS timeout);

    /*
     * @brief The local address after bind() or after the first send_to()
     *
     * The Arduino backend gives the address of the WiFi station interface.
     */
    Expected<Address, Error> local_address() const;

    bool is_open() const noexcept;
    void close() noexcept;

private:
    Private::UDPHandle m_handle;
};

} // namespace Network
} // namespace ducta

#include "ducta/Network/Private/UDPSocket.inl"

#endif // DUCTA_NETWORK_UDP_SOCKET_HPP
