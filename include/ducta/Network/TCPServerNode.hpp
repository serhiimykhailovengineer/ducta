#ifndef DUCTA_NETWORK_TCPSERVER_NODE_HPP
#define DUCTA_NETWORK_TCPSERVER_NODE_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Configuration/DefineConfig.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/Network/Private/TCPTransport.hpp"

namespace ducta {
namespace Network {

struct TCPServerNodeConfig
{
    uint16_t local_port = 0;
};

/* Listens for TCP clients. */
class TCPServerNode
{
public:
    using Config = TCPServerNodeConfig;
    using Packets = Span<Span<uint8_t const> const>;

    explicit TCPServerNode(Config const& config);
    Expected<void, Error> init();
    void iterate();
    void release();

    /* The returned bytes are valid until the next call to iterate() or release(). */
    Packets read() const;
    void write(Span<uint8_t const> packet);

private:
    Config m_config;
    Private::TCPTransport<Private::TCPServerEndpoint> m_transport;
    Private::Inbox m_inbox;
    Packets m_packets;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::TCPServerNodeConfig,
    ("local_port", local_port)
);

DEFINE_CONFIG_RULES(ducta::Network::TCPServerNodeConfig,
    ("local_port", config.local_port != 0, "set the local port")
);

#include "ducta/Network/Private/TCPServerNode.inl"

#endif // DUCTA_NETWORK_TCPSERVER_NODE_HPP
