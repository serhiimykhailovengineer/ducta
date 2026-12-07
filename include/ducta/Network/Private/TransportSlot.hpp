/**
 * @file TransportSlot.hpp
 * @brief Private storage for the one transport of a Receiver or Sender node
 *
 * The node keeps the transport inside itself (no heap): the slot has the size of the largest
 * transport, and open_transport() makes the transport that the configuration selects.
 */

#ifndef DUCTA_NETWORK_PRIVATE_TRANSPORT_SLOT_HPP
#define DUCTA_NETWORK_PRIVATE_TRANSPORT_SLOT_HPP

#include <new>

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/StringView.hpp"

#include "ducta/Network/Address.hpp"
#include "ducta/Network/Private/Error.hpp"
#include "ducta/Network/Private/TCPTransport.hpp"
#include "ducta/Network/Private/Transport.hpp"
#include "ducta/Network/Private/UDPTransport.hpp"
#if DUCTA_NETWORK_WEBSOCKET
#include "ducta/Network/Private/WebSocket/WSTransport.hpp"
#endif
#if DUCTA_NETWORK_SHM
#include "ducta/Network/Private/ShmTransport.hpp"
#endif

namespace ducta {
namespace Network {
namespace Private {

using TCPClientTransport = TCPTransport<TCPClientEndpoint>;
using TCPServerTransport = TCPTransport<TCPServerEndpoint>;

template <class Name>
bool valid_shm_name(Name const& name)
{
#if defined(__APPLE__)
    if (name.size() > 24)
    {
        return false;
    }
#endif
    for (char character : name)
    {
        if (character == '/' || character == '\\' || character == '\0')
        {
            return false;
        }
    }
    return !name.empty();
}

template <class... Types>
struct LargestOf;

template <class Type>
struct LargestOf<Type>
{
    static constexpr size_t size = sizeof(Type);
    static constexpr size_t align = alignof(Type);
};

template <class Type, class... Rest>
struct LargestOf<Type, Rest...>
{
    static constexpr size_t size = sizeof(Type) > LargestOf<Rest...>::size ? sizeof(Type) : LargestOf<Rest...>::size;
    static constexpr size_t align =
        alignof(Type) > LargestOf<Rest...>::align ? alignof(Type) : LargestOf<Rest...>::align;
};

class TransportSlot
{
    using Largest = LargestOf<
        UDPTransport, TCPClientTransport,
#if DUCTA_NETWORK_WEBSOCKET
        WSClientTransport, WSServerTransport,
#endif
#if DUCTA_NETWORK_SHM
        ShmTransport,
#endif
        TCPServerTransport>;

public:
    TransportSlot() = default;
    ~TransportSlot()
    {
        reset();
    }

    TransportSlot(TransportSlot const&) = delete;
    TransportSlot& operator=(TransportSlot const&) = delete;

    /* Make a transport (the transport that is there is destroyed first) */
    template <class Type>
    Type& emplace()
    {
        reset();
        Type* const transport = new (m_storage) Type();
        m_transport = transport;
        return *transport;
    }

    void reset() noexcept
    {
        if (m_transport != nullptr)
        {
            m_transport->~Transport();
            m_transport = nullptr;
        }
    }

    /* The transport, or nullptr */
    Transport* get() const noexcept
    {
        return m_transport;
    }

private:
    alignas(Largest::align) unsigned char m_storage[Largest::size];
    Transport* m_transport = nullptr;
};

/* What the configuration of a node selects */
struct TransportSettings
{
    StringView protocol; // "udp", "tcp" or "ws"
    StringView host;     // destination (UDP) or server (TCP, WebSocket); empty: none
    uint16_t port = 0;
    uint16_t local_port = 0;
    uint32_t retry_frames = 0;
    StringView path;        // WebSocket client
    StringView subprotocol; // WebSocket
    StringView name;        // for the log
    StringView segment;
    uint32_t ring_capacity = 0;
    bool shm_writer = false;
};

/*
 * @brief Make and open the transport of the settings
 *
 * - udp: bind local_port; send to host:port, or to the sender of the last datagram;
 * - tcp with host: connect to host:port (in the next frames);
 * - tcp without host: listen on local_port;
 * - ws: as tcp, with the WebSocket handshake and messages.
 */
inline Expected<void, Error> open_transport(TransportSlot& slot, TransportSettings const& settings)
{
    slot.reset();

    if (settings.protocol == StringView{"shm"})
    {
#if DUCTA_NETWORK_SHM
        if (!valid_shm_name(settings.segment) ||
            (settings.shm_writer && !shm_capacity_valid(settings.ring_capacity)))
        {
            return Unexpected<Error>{make_error("SHM: The segment name or capacity is invalid")};
        }
        return slot.emplace<ShmTransport>().open(settings.segment, settings.ring_capacity);
#else
        return Unexpected<Error>{make_error("SHM is off")};
#endif
    }

    if (settings.protocol == StringView{"udp"})
    {
        Address destination;
        if (!settings.host.empty())
        {
            auto resolved = Address::resolve(settings.host, settings.port);
            if (!resolved)
            {
                return Unexpected<Error>{resolved.error()};
            }
            destination = *resolved;
        }
        return slot.emplace<UDPTransport>().open(destination, settings.local_port, settings.name);
    }

    if (settings.protocol == StringView{"tcp"})
    {
        if (!settings.host.empty())
        {
            auto& transport = slot.emplace<TCPClientTransport>();
            transport.reset(settings.name);
            auto ready = transport.endpoint().init(settings.host, settings.port, settings.retry_frames);
            if (ready)
            {
                transport.endpoint().describe(settings.name);
            }
            return ready;
        }

        auto& transport = slot.emplace<TCPServerTransport>();
        transport.reset(settings.name);
        auto ready = transport.endpoint().init(settings.local_port);
        if (ready)
        {
            transport.endpoint().describe(settings.name);
        }
        return ready;
    }

    if (settings.protocol == StringView{"ws"})
    {
#if DUCTA_NETWORK_WEBSOCKET
        WSSettings ws;
        ws.path = settings.path;
        ws.host = settings.host;
        ws.port = settings.port;
        ws.subprotocol = settings.subprotocol;
        ws.name = settings.name;
        if (!settings.host.empty())
        {
            return slot.emplace<WSClientTransport>().open(ws, settings.retry_frames);
        }
        return slot.emplace<WSServerTransport>().open(settings.local_port, ws);
#else
        return Unexpected<Error>{make_error("WebSocket is switched off (DUCTA_NETWORK_WEBSOCKET is 0)")};
#endif
    }

    return Unexpected<Error>{make_error("The protocol is invalid")};
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_TRANSPORT_SLOT_HPP
