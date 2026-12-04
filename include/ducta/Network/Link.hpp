/**
 * @file Link.hpp
 * @brief An open connection that a Sender node can write to
 *
 * A Receiver node opens a socket and gives it as its output `link`. A Sender node that gets the
 * link on its input `link` sends over the same socket:
 * - TCP: the same connection (the same client of a server);
 * - UDP: from the port of the Receiver, thus the replies come back to the Receiver;
 * - WebSocket: one message (a server sends it to all its clients).
 *
 *     { "in.link": "out.link" }
 *
 * The Receiver keeps the socket: the link is valid from the first frame until release().
 */

#ifndef DUCTA_NETWORK_LINK_HPP
#define DUCTA_NETWORK_LINK_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"

namespace ducta {
namespace Network {

class Link
{
public:
    /* Kind of a WebSocket message; UDP and TCP do not use it */
    enum class Format : uint8_t
    {
        Binary,
        Text
    };

    /*
     * @brief Send bytes; the call does not wait
     *
     * Bytes that cannot go (no connection, no destination, full buffer) are dropped; the link
     * logs the first drop.
     */
    virtual void send(Span<uint8_t const> bytes, Format format) = 0;

    /* true if bytes can go now: TCP is connected, UDP has a destination */
    virtual bool connected() const noexcept = 0;

    Link(Link const&) = delete;
    Link& operator=(Link const&) = delete;

protected:
    Link() = default;
    ~Link() = default;
};

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_LINK_HPP
