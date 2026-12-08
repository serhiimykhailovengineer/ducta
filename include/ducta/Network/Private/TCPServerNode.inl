#ifndef DUCTA_NETWORK_PRIVATE_TCPSERVER_NODE_INL
#define DUCTA_NETWORK_PRIVATE_TCPSERVER_NODE_INL

#include "ducta/Network/TCPServerNode.hpp"

namespace ducta {
namespace Network {

inline TCPServerNode::TCPServerNode(Config const& config) : m_config(config)
{
}

inline Expected<void, Error> TCPServerNode::init()
{
    m_transport.reset("TCPServerNode");
    auto ready = m_transport.endpoint().init(m_config.local_port);
    if (ready)
    {
        m_transport.endpoint().describe("TCPServerNode");
    }
    return ready;
}

inline void TCPServerNode::iterate()
{
    m_inbox.clear();
    m_transport.poll();
    m_transport.receive(m_inbox);
    m_packets = m_inbox.pieces();
}

inline void TCPServerNode::release()
{
    m_transport.close();
    m_packets = {};
    m_inbox.clear();
}

inline TCPServerNode::Packets TCPServerNode::read() const
{
    return m_packets;
}

inline void TCPServerNode::write(Span<uint8_t const> packet)
{
    m_transport.send(packet);
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_TCPSERVER_NODE_INL
