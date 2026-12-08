#ifndef DUCTA_NETWORK_PRIVATE_SHMWRITER_NODE_INL
#define DUCTA_NETWORK_PRIVATE_SHMWRITER_NODE_INL

#include "ducta/Network/ShmWriterNode.hpp"

#if DUCTA_NETWORK_SHM

namespace ducta {
namespace Network {

inline ShmWriterNode::ShmWriterNode(Config const& config) : m_config(config)
{
}

inline Expected<void, Error> ShmWriterNode::init()
{
    if (!Private::valid_shm_name(m_config.name) || !Private::shm_capacity_valid(m_config.capacity))
    {
        return Unexpected<Error>{Private::make_error("SHM: The segment name or capacity is invalid")};
    }
    return m_transport.open({m_config.name.data(), m_config.name.size()}, m_config.capacity);
}

inline void ShmWriterNode::iterate()
{
}

inline void ShmWriterNode::release()
{
    m_transport.close();
}

inline void ShmWriterNode::write(Span<uint8_t const> packet)
{
    m_transport.send(packet);
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_SHM

#endif // DUCTA_NETWORK_PRIVATE_SHMWRITER_NODE_INL
