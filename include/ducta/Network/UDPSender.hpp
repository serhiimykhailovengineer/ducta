/**
 * @file UDPSender.hpp
 * @brief Node that sends raw bytes as UDP datagrams
 *
 * Each new value of the input `send` becomes one datagram to host:port.
 *
 *     DECLARE_NODE(UDPOut, ducta::Network::UDPSender);
 *
 *     "out": { "type": "UDPOut", "config": { "host": "192.168.1.20", "port": 14555 } }
 *     { "producer.bytes": "out.send" }
 *
 * If the system cannot send a datagram, the datagram is lost, the node logs the first error
 * and the pipeline continues. The node resolves a host name in init() (on a microcontroller,
 * connect the WiFi first).
 */

#ifndef DUCTA_NETWORK_UDP_SENDER_HPP
#define DUCTA_NETWORK_UDP_SENDER_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/String.hpp"

#include "ducta/Configuration/DefineConfig.hpp"

#include "ducta/IO/DefineInputs.hpp"
#include "ducta/IO/TInput.hpp"

#include "ducta/Network/Address.hpp"
#include "ducta/Network/UDPSocket.hpp"

namespace ducta {
namespace Network {

struct UDPSenderConfig
{
    /* Destination (numeric address or host name) */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> host;
    uint16_t port = 0;
};

class UDPSender
{
public:
    using Config = UDPSenderConfig;

public:
    /* Bytes of one datagram to send */
    IO::TInput<Span<uint8_t const> const&> send;

public:
    explicit UDPSender(Config const& config);

    /* Resolve the destination and open the socket */
    Expected<void, Error> init();
    void iterate();
    void release();

private:
    Config m_config;
    Address m_destination;
    UDPSocket m_socket;
    bool m_send_error_reported = false;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::UDPSenderConfig,
    ("host", host),
    ("port", port)
);

DEFINE_CONFIG_RULES(ducta::Network::UDPSenderConfig,
    ("host", !config.host.empty(), "must not be empty"),
    ("port", config.port != 0, "must not be 0")
);

DEFINE_NODE_INPUTS(ducta::Network::UDPSender, ("send", send));

#include "ducta/Network/Private/UDPSender.inl"

#endif // DUCTA_NETWORK_UDP_SENDER_HPP
