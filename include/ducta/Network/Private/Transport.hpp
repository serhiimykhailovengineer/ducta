/**
 * @file Transport.hpp
 * @brief Private base of the sockets that the Receiver and Sender nodes keep
 *
 * A transport is a Link (Sender writes to it) and also polls and receives (Receiver reads from
 * it). UDPTransport and TCPTransport<...> implement it.
 */

#ifndef DUCTA_NETWORK_PRIVATE_TRANSPORT_HPP
#define DUCTA_NETWORK_PRIVATE_TRANSPORT_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/StringView.hpp"

#include "ducta/Network/Link.hpp"
#include "ducta/Network/Private/Inbox.hpp"

namespace ducta {
namespace Network {
namespace Private {

inline StringView text_of(Error const& error)
{
    return StringView{error.message.data(), error.message.size()};
}

class Transport : public Link
{
public:
    virtual ~Transport() = default;

    /* Connect, accept a client, send the bytes that wait; called once in each frame */
    virtual void poll() = 0;

    /* Add the bytes that came to the inbox */
    virtual void receive(Inbox& inbox) = 0;

    /* Read and drop the bytes that came (a Sender with its own socket does not read) */
    virtual void discard() = 0;

    virtual void close() noexcept = 0;
};

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_TRANSPORT_HPP
