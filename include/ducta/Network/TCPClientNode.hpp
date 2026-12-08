#ifndef DUCTA_NETWORK_TCPCLIENT_NODE_HPP
#define DUCTA_NETWORK_TCPCLIENT_NODE_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Configuration/DefineConfig.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/Network/Private/TCPTransport.hpp"

namespace ducta {
namespace Network {

struct TCPClientNodeConfig
{
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> host;
    uint16_t port = 0;
    uint32_t retry_frames = 100;
};

/* Connects to a TCP server. */
class TCPClientNode
{
public:
    using Config = TCPClientNodeConfig;
    using Packets = Span<Span<uint8_t const> const>;

    explicit TCPClientNode(Config const& config);
    Expected<void, Error> init();
    void iterate();
    void release();

    /* The returned bytes are valid until the next call to iterate() or release(). */
    Packets read() const;
    void write(Span<uint8_t const> packet);

private:
    Config m_config;
    Private::TCPTransport<Private::TCPClientEndpoint> m_transport;
    Private::Inbox m_inbox;
    Packets m_packets;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::TCPClientNodeConfig,
    ("host", host),
    ("port", port),
    ("retry_frames", retry_frames)
);

DEFINE_CONFIG_RULES(ducta::Network::TCPClientNodeConfig,
    ("host", !config.host.empty(), "set the host"),
    ("port", config.port != 0, "set the port")
);

#include "ducta/Network/Private/TCPClientNode.inl"

#endif // DUCTA_NETWORK_TCPCLIENT_NODE_HPP
