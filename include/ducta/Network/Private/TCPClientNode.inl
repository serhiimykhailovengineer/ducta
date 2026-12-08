#ifndef DUCTA_NETWORK_PRIVATE_TCPCLIENT_NODE_INL
#define DUCTA_NETWORK_PRIVATE_TCPCLIENT_NODE_INL

#include "ducta/Network/TCPClientNode.hpp"

namespace ducta {
namespace Network {

inline TCPClientNode::TCPClientNode(Config const& config) : m_config(config)
{
}

inline Expected<void, Error> TCPClientNode::init()
{
    m_transport.reset("TCPClientNode");
    auto ready = m_transport.endpoint().init({m_config.host.data(), m_config.host.size()}, m_config.port, m_config.retry_frames);
    if (ready)
    {
        m_transport.endpoint().describe("TCPClientNode");
    }
    return ready;
}

inline void TCPClientNode::iterate()
{
    m_inbox.clear();
    m_transport.poll();
    m_transport.receive(m_inbox);
    m_packets = m_inbox.pieces();
}

inline void TCPClientNode::release()
{
    m_transport.close();
    m_packets = {};
    m_inbox.clear();
}

inline TCPClientNode::Packets TCPClientNode::read() const
{
    return m_packets;
}

inline void TCPClientNode::write(Span<uint8_t const> packet)
{
    m_transport.send(packet);
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_TCPCLIENT_NODE_INL
