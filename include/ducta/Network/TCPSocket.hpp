/**
 * @file TCPSocket.hpp
 * @brief Non-blocking TCP socket (IPv4): a client connection or a listening server
 *
 *     TCPSocket client;
 *     client.connect(address);          // does not wait
 *     client.finish_connect();          // call until it gives true
 *     client.send(bytes);
 *
 *     TCPSocket server;
 *     server.listen(Address::any(9000));
 *     TCPSocket connection;
 *     server.accept(connection);        // gives true when a client has come
 *
 * Functions do not block, except receive(), which waits up to its timeout.
 * Functions do not throw: errors come back as Error.
 *
 * TCP is a stream of bytes: send() and receive() do not keep the boundaries of the messages.
 * The socket works on BSD sockets, Winsock and Arduino WiFiClient / WiFiServer
 * (see Private/Backend.hpp). A socket cannot be copied or moved.
 */

#ifndef DUCTA_NETWORK_TCP_SOCKET_HPP
#define DUCTA_NETWORK_TCP_SOCKET_HPP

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

class TCPSocket
{
public:
    TCPSocket() = default;
    ~TCPSocket();

    TCPSocket(TCPSocket const&) = delete;
    TCPSocket& operator=(TCPSocket const&) = delete;
    TCPSocket(TCPSocket&&) = delete;
    TCPSocket& operator=(TCPSocket&&) = delete;

    /*
     * @brief Start a connection to a server (closes the open socket first)
     * @return true if the socket is connected, false if the connection is in progress
     *         (call finish_connect() later). On the Arduino backend the call waits until
     *         the connection is ready or has failed.
     */
    Expected<bool, Error> connect(Address const& server);

    /*
     * @brief Check a connection that connect() started
     * @return true if the socket is connected, false if the connection is still in progress
     */
    Expected<bool, Error> finish_connect();

    /*
     * @brief Listen for clients on a local address (closes the open socket first)
     *
     * The Arduino backend listens on all interfaces and uses only the port of the address.
     */
    Expected<void, Error> listen(Address const& local);

    /*
     * @brief Take one waiting client
     * @param client Gets the connection (a socket that is open is closed first)
     * @return true if a client came, false if no client is waiting
     */
    Expected<bool, Error> accept(TCPSocket& client);

    /*
     * @brief Send bytes
     * @return The number of bytes that the system took; it can be less than data.size() or 0
     *         if the system cannot take more now. An error means that the connection is lost.
     */
    Expected<size_t, Error> send(Span<uint8_t const> data);

    /*
     * @brief Receive bytes
     * @param buffer Buffer for the bytes (not empty)
     * @param timeout Longest time to wait; zero does not wait
     * @return The number of bytes in buffer, or no value if no bytes came in the time.
     *         The value 0 means that the other side has closed the connection.
     */
    Expected<Optional<size_t>, Error> receive(Span<uint8_t> buffer, Chrono::TimestampUS timeout);

    /* The local address of a bound or connected socket */
    Expected<Address, Error> local_address() const;

    bool is_open() const noexcept;
    void close() noexcept;

private:
    Private::TCPHandle m_handle;
};

} // namespace Network
} // namespace ducta

#include "ducta/Network/Private/TCPSocket.inl"

#endif // DUCTA_NETWORK_TCP_SOCKET_HPP
