#ifndef DUCTA_NETWORK_PRIVATE_WSSERVER_NODE_INL
#define DUCTA_NETWORK_PRIVATE_WSSERVER_NODE_INL

#include "ducta/Network/WSServerNode.hpp"

#if DUCTA_NETWORK_WEBSOCKET

namespace ducta {
namespace Network {

inline WSServerNode::WSServerNode(Config const& config) : m_config(config)
{
}

inline Expected<void, Error> WSServerNode::init()
{
    Private::WSSettings settings;
    settings.name = "WSServerNode";
    settings.subprotocol = {m_config.subprotocol.data(), m_config.subprotocol.size()};
    return m_transport.open(m_config.local_port, settings);
}

inline void WSServerNode::iterate()
{
    m_inbox.clear();
    m_transport.poll();
    m_transport.receive(m_config.discard_incoming ? nullptr : &m_inbox);
    m_packets = m_inbox.pieces();
}

inline void WSServerNode::release()
{
    m_transport.close();
    m_packets = {};
    m_inbox.clear();
}

inline WSServerNode::Packets WSServerNode::read() const
{
    return m_packets;
}

inline void WSServerNode::write(Span<uint8_t const> packet)
{
    write(packet, m_config.format == "text");
}

inline void WSServerNode::write(Span<uint8_t const> packet, bool text)
{
    m_transport.send(packet, text);
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_WEBSOCKET

#endif // DUCTA_NETWORK_PRIVATE_WSSERVER_NODE_INL
