#ifndef DUCTA_NETWORK_WSSERVER_NODE_HPP
#define DUCTA_NETWORK_WSSERVER_NODE_HPP

#include "ducta/Core/Config.hpp"

#if DUCTA_NETWORK_WEBSOCKET

#include "ducta/Configuration/DefineConfig.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/Network/Private/WebSocket/WSTransport.hpp"

namespace ducta {
namespace Network {

struct WSServerNodeConfig
{
    uint16_t local_port = 0;
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> subprotocol;
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> format;
    /* Keep control frames active when the node drops incoming messages. */
    bool discard_incoming = false;
};

/* Listens for WebSocket clients. */
class WSServerNode
{
public:
    using Config = WSServerNodeConfig;
    using Packets = Span<Span<uint8_t const> const>;

    explicit WSServerNode(Config const& config);
    Expected<void, Error> init();
    void iterate();
    void release();

    /* The returned bytes are valid until the next call to iterate() or release(). */
    Packets read() const;
    void write(Span<uint8_t const> packet);
    void write(Span<uint8_t const> packet, bool text);

private:
    Config m_config;
    Private::WSServerTransport m_transport;
    Private::Inbox m_inbox;
    Packets m_packets;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::WSServerNodeConfig,
    ("local_port", local_port),
    ("subprotocol", subprotocol),
    ("format", format),
    ("discard_incoming", discard_incoming)
);

DEFINE_CONFIG_RULES(ducta::Network::WSServerNodeConfig,
    ("local_port", config.local_port != 0, "set the local port"),
    ("format", config.format.empty() || config.format == "binary" || config.format == "text",
     "use binary or text")
);

#include "ducta/Network/Private/WSServerNode.inl"

#endif // DUCTA_NETWORK_WEBSOCKET

#endif // DUCTA_NETWORK_WSSERVER_NODE_HPP
