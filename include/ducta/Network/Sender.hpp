/**
 * @file Sender.hpp
 * @brief Node that sends raw bytes over UDP or TCP
 *
 * Put the node at the end of the frame. The node sends each item in the input `send`:
 * - over the socket of a Receiver node, if the input `link` is connected and the configuration
 *   has no protocol (the usual case for a connection in both directions);
 * - over the own socket of the node, if the configuration has a protocol (the input `link` is
 *   not used then).
 *
 *     DECLARE_NODE(Sender, ducta::Network::Sender);
 *
 *     "out": { "type": "Sender" }
 *     { "encoder.packets": "out.send" }, { "in.link": "out.link" }
 *
 *     "telemetry": { "type": "Sender", "config": { "protocol": "udp", "host": "192.168.1.20", "port": 14555 } }
 *
 * Own socket:
 * - "udp": a datagram for each item, to host:port (from local_port; 0: the system selects it);
 * - "tcp" with host and port: connect to the server (again retry_frames frames after a failure);
 * - "tcp" with local_port: listen and send to the client that is connected;
 * - "ws": as "tcp", each item is one WebSocket message (a server sends it to all clients).
 * - "shm": each item is one entry in the shared memory segment with the configured name.
 * format ("binary" or "text") is the kind of the WebSocket messages, also over the link; the bytes
 * of a text message must be UTF-8.
 * The node reads and drops the bytes that come to its own socket.
 *
 * The node does not wait. TCP bytes that the system cannot take at once wait in a buffer of
 * DUCTA_TCP_BUFFER_BYTES; bytes that do not fit, or come when there is no connection, are dropped
 * (logged once).
 */

#ifndef DUCTA_NETWORK_SENDER_HPP
#define DUCTA_NETWORK_SENDER_HPP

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

#include "ducta/Network/Link.hpp"
#include "ducta/Network/Private/TransportSlot.hpp"

namespace ducta {
namespace Network {

struct SenderConfig
{
    /* Empty: send over the input `link`; "udp", "tcp" or "ws": open an own socket */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> protocol;

    /* Remote side (numeric address or host name): UDP destination, TCP server */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> host;
    uint16_t port = 0;

    /* UDP: port to send from; TCP: port that listens */
    uint16_t local_port = 0;

    /* TCP and WebSocket client: frames to wait before the next connection attempt */
    uint32_t retry_frames = 100;

    /* WebSocket client: path of the request (empty: "/") */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> path;

    /* WebSocket: subprotocol that the client asks for and the server accepts (empty: none) */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> subprotocol;

    /* WebSocket: kind of the messages, "binary" (empty) or "text" */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> format;

    /* Shared memory segment name and ring capacity in bytes */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> name;
    uint32_t capacity = 1024 * 1024;
};

class Sender
{
public:
    using Config = SenderConfig;
    using Packets = Span<Span<uint8_t const> const>;

public:
    /* Packets to send */
    IO::TInput<Packets const&> send;

    /* Socket of a Receiver node */
    IO::TInput<Link* const&> link;

public:
    explicit Sender(Config const& config);

    /* Open the own socket, if the configuration has a protocol */
    Expected<void, Error> init();
    void iterate();
    void release();

private:
    Config m_config;
    Private::TransportSlot m_transport;
    Link* m_link = nullptr;
    bool m_no_link_reported = false;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::SenderConfig,
    ("protocol", protocol),
    ("host", host),
    ("port", port),
    ("local_port", local_port),
    ("retry_frames", retry_frames),
    ("path", path),
    ("subprotocol", subprotocol),
    ("format", format),
    ("name", name),
    ("capacity", capacity)
);

DEFINE_CONFIG_RULES(ducta::Network::SenderConfig,
    ("protocol", config.protocol.empty() || config.protocol == "udp" || config.protocol == "tcp" ||
                     config.protocol == "ws" || (DUCTA_NETWORK_SHM && config.protocol == "shm"),
     "must be empty (send over the link), udp, tcp, ws, or shm when available"),
    ("name", config.protocol != "shm" || ducta::Network::Private::valid_shm_name(config.name),
     "shm requires a valid segment name"),
    ("capacity", config.protocol != "shm" ||
                     (config.capacity != 0 && (config.capacity & (config.capacity - 1)) == 0),
     "shm capacity must be a power of two"),
    ("format", config.format.empty() || config.format == "binary" || config.format == "text",
     "must be binary or text"),
    ("protocol", !config.protocol.empty() || (config.host.empty() && config.local_port == 0),
     "host and local_port need a protocol (without one the node sends over the link)"),
    ("port", config.host.empty() || config.port != 0, "must not be 0 when host is set"),
    ("host", config.protocol != "udp" || !config.host.empty(), "udp: must not be empty"),
    ("local_port", (config.protocol != "tcp" && config.protocol != "ws") ||
                       config.host.empty() != (config.local_port == 0),
     "tcp, ws: set host and port to connect, or local_port to listen (not both)")
);

DEFINE_NODE_INPUTS(ducta::Network::Sender,
    ("send", send),
    ("link", link)
);

#include "ducta/Network/Private/Sender.inl"

#endif // DUCTA_NETWORK_SENDER_HPP
