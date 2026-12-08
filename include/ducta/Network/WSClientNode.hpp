#ifndef DUCTA_NETWORK_WSCLIENT_NODE_HPP
#define DUCTA_NETWORK_WSCLIENT_NODE_HPP

#include "ducta/Core/Config.hpp"

#if DUCTA_NETWORK_WEBSOCKET

#include "ducta/Configuration/DefineConfig.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/Network/Private/WebSocket/WSTransport.hpp"

namespace ducta {
namespace Network {

struct WSClientNodeConfig
{
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> host;
    uint16_t port = 0;
    uint32_t retry_frames = 100;
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> path;
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> subprotocol;
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> format;
    /* Keep control frames active when the node drops incoming messages. */
    bool discard_incoming = false;
};

/* Connects to a WebSocket server. */
class WSClientNode
{
public:
    using Config = WSClientNodeConfig;
    using Packets = Span<Span<uint8_t const> const>;

    explicit WSClientNode(Config const& config);
    Expected<void, Error> init();
    void iterate();
    void release();

    /* The returned bytes are valid until the next call to iterate() or release(). */
    Packets read() const;
    void write(Span<uint8_t const> packet);
    void write(Span<uint8_t const> packet, bool text);

private:
    Config m_config;
    Private::WSClientTransport m_transport;
    Private::Inbox m_inbox;
    Packets m_packets;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::WSClientNodeConfig,
    ("host", host),
    ("port", port),
    ("retry_frames", retry_frames),
    ("path", path),
    ("subprotocol", subprotocol),
    ("format", format),
    ("discard_incoming", discard_incoming)
);

DEFINE_CONFIG_RULES(ducta::Network::WSClientNodeConfig,
    ("host", !config.host.empty(), "set the host"),
    ("port", config.port != 0, "set the port"),
    ("format", config.format.empty() || config.format == "binary" || config.format == "text",
     "use binary or text")
);

#include "ducta/Network/Private/WSClientNode.inl"

#endif // DUCTA_NETWORK_WEBSOCKET

#endif // DUCTA_NETWORK_WSCLIENT_NODE_HPP
