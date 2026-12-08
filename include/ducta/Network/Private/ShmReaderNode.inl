#ifndef DUCTA_NETWORK_PRIVATE_SHMREADER_NODE_INL
#define DUCTA_NETWORK_PRIVATE_SHMREADER_NODE_INL

#include "ducta/Network/ShmReaderNode.hpp"

#if DUCTA_NETWORK_SHM

namespace ducta {
namespace Network {

inline ShmReaderNode::ShmReaderNode(Config const& config) : m_config(config)
{
}

inline Expected<void, Error> ShmReaderNode::init()
{
    if (!Private::valid_shm_name(m_config.name))
    {
        return Unexpected<Error>{Private::make_error("SHM: The segment name is invalid")};
    }
    return m_transport.open({m_config.name.data(), m_config.name.size()}, 0);
}

inline void ShmReaderNode::iterate()
{
    m_inbox.clear();
    m_transport.poll();
    m_transport.receive(m_inbox);
    m_packets = m_inbox.pieces();
}

inline void ShmReaderNode::release()
{
    m_transport.close();
    m_packets = {};
    m_inbox.clear();
}

inline ShmReaderNode::Packets ShmReaderNode::read() const
{
    return m_packets;
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_SHM

#endif // DUCTA_NETWORK_PRIVATE_SHMREADER_NODE_INL
