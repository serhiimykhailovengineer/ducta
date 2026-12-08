#ifndef DUCTA_NETWORK_SHMREADER_NODE_HPP
#define DUCTA_NETWORK_SHMREADER_NODE_HPP

#include "ducta/Core/Config.hpp"

#if DUCTA_NETWORK_SHM

#include "ducta/Configuration/DefineConfig.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/Network/Private/ShmTransport.hpp"

namespace ducta {
namespace Network {

struct ShmReaderNodeConfig
{
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> name;
};

/* Reads entries from a shared memory ring. */
class ShmReaderNode
{
public:
    using Config = ShmReaderNodeConfig;
    using Packets = Span<Span<uint8_t const> const>;

    explicit ShmReaderNode(Config const& config);
    Expected<void, Error> init();
    void iterate();
    void release();

    /* The returned bytes are valid until the next call to iterate() or release(). */
    Packets read() const;

private:
    Config m_config;
    Private::ShmTransport m_transport;
    Private::Inbox m_inbox;
    Packets m_packets;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::ShmReaderNodeConfig,
    ("name", name)
);

DEFINE_CONFIG_RULES(ducta::Network::ShmReaderNodeConfig,
    ("name", ducta::Network::Private::valid_shm_name(config.name), "set a valid segment name")
);

#include "ducta/Network/Private/ShmReaderNode.inl"

#endif // DUCTA_NETWORK_SHM

#endif // DUCTA_NETWORK_SHMREADER_NODE_HPP
