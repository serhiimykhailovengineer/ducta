#ifndef DUCTA_NETWORK_UDP_NODE_INL
#define DUCTA_NETWORK_UDP_NODE_INL

#include "ducta/Network/UDPNode.hpp"

namespace ducta {
namespace Network {

inline UDPNode::UDPNode(Config const& config) : m_config(config)
{
}

inline Expected<void, Error> UDPNode::init()
{
    Address destination;
    if (!m_config.host.empty())
    {
        auto const resolved = Address::resolve({m_config.host.data(), m_config.host.size()}, m_config.port);
        if (!resolved)
        {
            return Unexpected<Error>{resolved.error()};
        }
        destination = *resolved;
    }
    return m_transport.open(destination, m_config.local_port, "UDPNode");
}

inline void UDPNode::iterate()
{
    m_inbox.clear();
    m_transport.receive(m_inbox);
    m_packets = m_inbox.pieces();
}

inline void UDPNode::release()
{
    m_transport.close();
    m_packets = {};
    m_inbox.clear();
}

inline Stream::Reader::Packets UDPNode::read() const
{
    return m_packets;
}

inline void UDPNode::write(Span<uint8_t const> packet)
{
    m_transport.send(packet, Link::Format::Binary);
}

} // namespace Network

namespace Pipeline {

template <>
struct NodeContracts<Network::UDPNode>
{
    using types = ContractList<Stream::Writer, Stream::Reader>;
};

template <>
struct ContractAdapter<Network::UDPNode, Stream::Writer>
{
    static Stream::Writer make(Network::UDPNode& node)
    {
        return Stream::Writer{&node, +[](void* object, Span<uint8_t const> packet) {
            static_cast<Network::UDPNode*>(object)->write(packet);
        }};
    }
};

template <>
struct ContractAdapter<Network::UDPNode, Stream::Reader>
{
    static Stream::Reader make(Network::UDPNode& node)
    {
        return Stream::Reader{&node, +[](void* object) {
            return static_cast<Network::UDPNode*>(object)->read();
        }};
    }
};

} // namespace Pipeline
} // namespace ducta

#endif // DUCTA_NETWORK_UDP_NODE_INL
