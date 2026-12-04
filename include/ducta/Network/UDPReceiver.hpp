/**
 * @file UDPReceiver.hpp
 * @brief Node that receives UDP datagrams as raw bytes
 *
 * A datagram that comes to local_port becomes a new value of the output `received`.
 *
 *     DECLARE_NODE(UDPIn, ducta::Network::UDPReceiver);
 *
 *     "in": { "type": "UDPIn", "config": { "local_port": 14550 } }
 *     { "in.received": "consumer.bytes" }
 *
 * The node does not wait. It reads at most one datagram in each frame (the oldest one);
 * the next datagrams stay in the buffer of the system until the next frames. The value of
 * `received` refers to the buffer of the node: it is valid until the next frame.
 *
 * If the system cannot receive, the node logs the first error and the pipeline continues.
 */

#ifndef DUCTA_NETWORK_UDP_RECEIVER_HPP
#define DUCTA_NETWORK_UDP_RECEIVER_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/Vector.hpp"

#include "ducta/Configuration/DefineConfig.hpp"

#include "ducta/IO/DefineOutputs.hpp"
#include "ducta/IO/TOutput.hpp"

#include "ducta/Network/UDPSocket.hpp"

namespace ducta {
namespace Network {

struct UDPReceiverConfig
{
    /* Port that receives */
    uint16_t local_port = 0;
};

class UDPReceiver
{
public:
    using Config = UDPReceiverConfig;

public:
    /* Bytes of one received datagram */
    IO::TOutput<Span<uint8_t const>> received;

public:
    explicit UDPReceiver(Config const& config);

    /* Open and bind the socket */
    Expected<void, Error> init();
    void iterate();
    void release();

private:
    Config m_config;
    UDPSocket m_socket;
    Vector<uint8_t, DUCTA_MAX_DATAGRAM_BYTES> m_buffer;
    bool m_receive_error_reported = false;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::UDPReceiverConfig,
    ("local_port", local_port)
);

DEFINE_CONFIG_RULES(ducta::Network::UDPReceiverConfig,
    ("local_port", config.local_port != 0, "must not be 0")
);

DEFINE_NODE_OUTPUTS(ducta::Network::UDPReceiver, ("received", received));

#include "ducta/Network/Private/UDPReceiver.inl"

#endif // DUCTA_NETWORK_UDP_RECEIVER_HPP
