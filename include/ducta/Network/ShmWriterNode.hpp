#ifndef DUCTA_NETWORK_SHMWRITER_NODE_HPP
#define DUCTA_NETWORK_SHMWRITER_NODE_HPP

#include "ducta/Core/Config.hpp"

#if DUCTA_NETWORK_SHM

#include "ducta/Configuration/DefineConfig.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/Network/Private/ShmTransport.hpp"

namespace ducta {
namespace Network {

struct ShmWriterNodeConfig
{
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> name;
    uint32_t capacity = 1024 * 1024;
};

/* Writes entries to a shared memory ring. */
class ShmWriterNode
{
public:
    using Config = ShmWriterNodeConfig;

    explicit ShmWriterNode(Config const& config);
    Expected<void, Error> init();
    void iterate();
    void release();

    void write(Span<uint8_t const> packet);

private:
    Config m_config;
    Private::ShmTransport m_transport;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::ShmWriterNodeConfig,
    ("name", name),
    ("capacity", capacity)
);

DEFINE_CONFIG_RULES(ducta::Network::ShmWriterNodeConfig,
    ("name", ducta::Network::Private::valid_shm_name(config.name), "set a valid segment name"),
    ("capacity", ducta::Network::Private::shm_capacity_valid(config.capacity),
     "capacity must be a power of two")
);

#include "ducta/Network/Private/ShmWriterNode.inl"

#endif // DUCTA_NETWORK_SHM

#endif // DUCTA_NETWORK_SHMWRITER_NODE_HPP
