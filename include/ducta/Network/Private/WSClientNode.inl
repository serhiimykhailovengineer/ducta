#ifndef DUCTA_NETWORK_PRIVATE_WSCLIENT_NODE_INL
#define DUCTA_NETWORK_PRIVATE_WSCLIENT_NODE_INL

#include "ducta/Network/WSClientNode.hpp"

#if DUCTA_NETWORK_WEBSOCKET

namespace ducta {
namespace Network {

inline WSClientNode::WSClientNode(Config const& config) : m_config(config)
{
}

inline Expected<void, Error> WSClientNode::init()
{
    Private::WSSettings settings;
    settings.name = "WSClientNode";
    settings.subprotocol = {m_config.subprotocol.data(), m_config.subprotocol.size()};
    settings.host = {m_config.host.data(), m_config.host.size()};
    settings.port = m_config.port;
    settings.path = {m_config.path.data(), m_config.path.size()};
    return m_transport.open(settings, m_config.retry_frames);
}

inline void WSClientNode::iterate()
{
    m_inbox.clear();
    m_transport.poll();
    m_transport.receive(m_config.discard_incoming ? nullptr : &m_inbox);
    m_packets = m_inbox.pieces();
}

inline void WSClientNode::release()
{
    m_transport.close();
    m_packets = {};
    m_inbox.clear();
}

inline WSClientNode::Packets WSClientNode::read() const
{
    return m_packets;
}

inline void WSClientNode::write(Span<uint8_t const> packet)
{
    write(packet, m_config.format == "text");
}

inline void WSClientNode::write(Span<uint8_t const> packet, bool text)
{
    m_transport.send(packet, text);
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_WEBSOCKET

#endif // DUCTA_NETWORK_PRIVATE_WSCLIENT_NODE_INL
