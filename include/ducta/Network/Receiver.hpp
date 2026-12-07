/**
 * @file Receiver.hpp
 * @brief Node that opens a UDP or TCP socket and receives raw bytes
 *
 * Put the node at the start of the frame. In each frame the output `received` gets the list of
 * all bytes that came in the frame; no new value if none came. The output `link` gives the
 * socket to a Sender node, which sends over it at the end of the frame (see Link.hpp).
 *
 *     DECLARE_NODE(Receiver, ducta::Network::Receiver);
 *
 *     "in": { "type": "Receiver", "config": { "protocol": "tcp", "host": "127.0.0.1", "port": 5760 } }
 *     { "in.received": "decoder.bytes" }, { "in.link": "out.link" }
 *
 * Configuration:
 * - "udp": the socket receives on local_port (0: the system selects a port, for replies only).
 *   A Sender on the link sends to host:port, or (without host) to the sender of the last datagram.
 *   Each datagram is one item of the list.
 * - "tcp" with host and port: connect to the server; connect again retry_frames frames after the
 *   connection fails or is lost.
 * - "tcp" with local_port: listen and keep one client; when it goes away, take the next one.
 *   TCP is a stream: all bytes of the frame are one item of the list.
 * - "ws" with host and port (and path): connect to a WebSocket server, as "tcp".
 * - "ws" with local_port: a WebSocket server with up to DUCTA_MAX_WS_CLIENTS clients; a Sender on
 *   the link sends each message to all clients.
 *   Each WebSocket message (text or binary, joined if it came in fragments) is one item.
 *   subprotocol: the client asks for it; the server accepts it if the client asks for it.
 * - "shm": read one entry per item from the shared memory segment with the configured name.
 *
 * Limits of one frame: DUCTA_MAX_RECEIVED_PER_FRAME items. With the embedded backend the items
 * have at most DUCTA_RECEIVE_BUFFER_BYTES together, and a datagram is read only if
 * DUCTA_MAX_DATAGRAM_BYTES are free (a longer datagram is cut). The bytes that do not fit stay
 * in the system and come in the next frames. The list and its bytes are valid until the next
 * frame.
 *
 * The node does not wait. It resolves a host name in init() (on a microcontroller, connect
 * the WiFi first).
 */

#ifndef DUCTA_NETWORK_RECEIVER_HPP
#define DUCTA_NETWORK_RECEIVER_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/String.hpp"

#include "ducta/Configuration/DefineConfig.hpp"

#include "ducta/IO/DefineOutputs.hpp"
#include "ducta/IO/TOutput.hpp"

#include "ducta/Network/Link.hpp"
#include "ducta/Network/Private/Inbox.hpp"
#include "ducta/Network/Private/TransportSlot.hpp"

namespace ducta {
namespace Network {

struct ReceiverConfig
{
    /* "udp", "tcp" or "ws" (WebSocket) */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> protocol;

    /* Remote side (numeric address or host name): UDP destination of the link, TCP server */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> host;
    uint16_t port = 0;

    /* Port that receives (UDP) or listens (TCP) */
    uint16_t local_port = 0;

    /* TCP and WebSocket client: frames to wait before the next connection attempt */
    uint32_t retry_frames = 100;

    /* WebSocket client: path of the request (empty: "/") */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> path;

    /* WebSocket: subprotocol that the client asks for and the server accepts (empty: none) */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> subprotocol;

    /* Shared memory segment name */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> name;
};

class Receiver
{
public:
    using Config = ReceiverConfig;

    /* One item: one UDP datagram, one WebSocket message, one SHM entry, or the TCP bytes */
    using Received = Span<Span<uint8_t const> const>;

public:
    /* The bytes that came in this frame */
    IO::TOutput<Received> received;

    /* The socket, for a Sender node */
    IO::TOutput<Link*> link;

public:
    explicit Receiver(Config const& config);

    /* Open the socket */
    Expected<void, Error> init();
    void iterate();
    void release();

private:
    Config m_config;
    Private::TransportSlot m_transport;
    Private::Inbox m_inbox;
};

} // namespace Network
} // namespace ducta

DEFINE_CONFIG(ducta::Network::ReceiverConfig,
    ("protocol", protocol),
    ("host", host),
    ("port", port),
    ("local_port", local_port),
    ("retry_frames", retry_frames),
    ("path", path),
    ("subprotocol", subprotocol),
    ("name", name)
);

DEFINE_CONFIG_RULES(ducta::Network::ReceiverConfig,
    ("protocol", config.protocol == "udp" || config.protocol == "tcp" || config.protocol == "ws" ||
                     (DUCTA_NETWORK_SHM && config.protocol == "shm"),
     "must be udp, tcp or ws, or shm when available"),
    ("name", config.protocol != "shm" || ducta::Network::Private::valid_shm_name(config.name),
     "shm requires a valid segment name"),
    ("port", config.host.empty() || config.port != 0, "must not be 0 when host is set"),
    ("local_port", config.protocol != "udp" || !config.host.empty() || config.local_port != 0,
     "udp: set local_port to receive, or host and port to send first"),
    ("local_port", (config.protocol != "tcp" && config.protocol != "ws") ||
                       config.host.empty() != (config.local_port == 0),
     "tcp, ws: set host and port to connect, or local_port to listen (not both)")
);

DEFINE_NODE_OUTPUTS(ducta::Network::Receiver,
    ("received", received),
    ("link", link)
);

#include "ducta/Network/Private/Receiver.inl"

#endif // DUCTA_NETWORK_RECEIVER_HPP
