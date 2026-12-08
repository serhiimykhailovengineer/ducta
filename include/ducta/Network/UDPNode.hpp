#ifndef DUCTA_NETWORK_UDP_NODE_HPP
#define DUCTA_NETWORK_UDP_NODE_HPP

#include "ducta/Configuration/DefineConfig.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/Network/Private/UDPTransport.hpp"

namespace ducta {
namespace Network {

struct UDPNodeConfig
{
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> host;
    uint16_t port = 0;
    uint16_t local_port = 0;
};

/* Owns one UDP socket. */
class UDPNode
{
public:
    using Config = UDPNodeConfig;
    using Packets = Span<Span<uint8_t const> const>;

    explicit UDPNode(Config const& config);
    Expected<void, Error> init();
    void iterate();
    void release();

    /* The returned bytes are valid until the next call to iterate() or release(). */
    Packets read() const;
    void write(Span<uint8_t const> packet);

private:
    Config m_config;
    Private::UDPTransport m_transport;
    Private::Inbox m_inbox;
    Packets m_packets;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::UDPNodeConfig,
    ("host", host),
    ("port", port),
    ("local_port", local_port)
);

DEFINE_CONFIG_RULES(ducta::Network::UDPNodeConfig,
    ("port", config.host.empty() || config.port != 0, "must not be 0 when host is set"),
    ("local_port", !config.host.empty() || config.local_port != 0,
     "set local_port to receive, or host and port to send first")
);

#include "ducta/Network/Private/UDPNode.inl"

#endif // DUCTA_NETWORK_UDP_NODE_HPP
