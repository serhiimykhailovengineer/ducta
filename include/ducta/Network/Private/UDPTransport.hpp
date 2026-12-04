/**
 * @file UDPTransport.hpp
 * @brief Private UDP transport of the Receiver and Sender nodes
 *
 * The socket is bound to local_port (0: the system selects a port), thus it receives the
 * datagrams to that port and the replies to the datagrams that it sends. send() goes to the
 * destination of the configuration or, without one, to the sender of the last datagram.
 */

#ifndef DUCTA_NETWORK_PRIVATE_UDP_TRANSPORT_HPP
#define DUCTA_NETWORK_PRIVATE_UDP_TRANSPORT_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/StringView.hpp"

#include "ducta/Network/Address.hpp"
#include "ducta/Network/UDPSocket.hpp"
#include "ducta/Network/Private/Transport.hpp"

#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Network {
namespace Private {

#if defined(DUCTA_USE_EMBEDDED_BACKEND)
/* Longest datagram that is received without a cut */
constexpr size_t kMaxReceivedDatagram = DUCTA_MAX_DATAGRAM_BYTES;
static_assert(DUCTA_RECEIVE_BUFFER_BYTES >= DUCTA_MAX_DATAGRAM_BYTES,
              "DUCTA_RECEIVE_BUFFER_BYTES must be at least DUCTA_MAX_DATAGRAM_BYTES");
#else
/* Largest payload of an IPv4 UDP datagram */
constexpr size_t kMaxReceivedDatagram = 65507;
#endif

class UDPTransport final : public Transport
{
public:
    /*
     * @brief Bind the socket
     * @param destination Where send() goes; not valid: to the sender of the last datagram
     */
    Expected<void, Error> open(Address const& destination, uint16_t local_port, StringView name)
    {
        m_name = name;
        m_destination = destination;
        m_peer = Address{};
        m_drop_reported = false;
        m_receive_error_reported = false;

        auto bound = m_socket.bind(Address::any(local_port));
        if (!bound)
        {
            return bound;
        }

        auto const local = m_socket.local_address();
        auto const local_text = local ? local->to_string() : Address::Text{};
        auto const destination_text = m_destination.to_string();
        DUCTA_LOG_INFO("{}: UDP on {}, sends to {}", m_name, StringView{local_text.data(), local_text.size()},
                       m_destination.valid() ? StringView{destination_text.data(), destination_text.size()}
                                             : StringView{"the sender of the last datagram"});
        return {};
    }

    void send(Span<uint8_t const> bytes, Link::Format) override
    {
        Address const& to = m_destination.valid() ? m_destination : m_peer;
        if (!to.valid())
        {
            report_drop(StringView{"no datagram came yet, thus there is no destination"});
            return;
        }

        auto sent = m_socket.send_to(bytes, to);
        if (!sent)
        {
            report_drop(text_of(sent.error()));
            return;
        }
        m_drop_reported = false;
    }

    bool connected() const noexcept override
    {
        return m_socket.is_open() && (m_destination.valid() || m_peer.valid());
    }

    void poll() override
    {
    }

    void receive(Inbox& inbox) override
    {
        while (inbox.can_add_piece())
        {
            Span<uint8_t> const space = inbox.space(kMaxReceivedDatagram, kMaxReceivedDatagram);
            if (space.empty())
            {
                return;
            }

            Optional<size_t> size;
            if (!read(space, size) || !size)
            {
                return;
            }
            inbox.commit(*size, true);
        }
    }

    void discard() override
    {
        uint8_t buffer[16];
        for (size_t i = 0; i < DUCTA_MAX_RECEIVED_PER_FRAME; ++i)
        {
            Optional<size_t> size;
            if (!read(Span<uint8_t>{buffer, sizeof(buffer)}, size) || !size)
            {
                return;
            }
        }
    }

    void close() noexcept override
    {
        m_socket.close();
    }

private:
    /* false on an error; size has no value if no datagram waits */
    bool read(Span<uint8_t> buffer, Optional<size_t>& size)
    {
        if (!m_socket.is_open())
        {
            return false;
        }

        Address sender;
        auto received = m_socket.receive_from(buffer, sender, Chrono::TimestampUS{0});
        if (!received)
        {
            if (!m_receive_error_reported)
            {
                m_receive_error_reported = true;
                DUCTA_LOG_ERROR("{}: UDP receive error ({}); the next errors are not logged until a datagram comes",
                                m_name, text_of(received.error()));
            }
            return false;
        }

        size = *received;
        if (size)
        {
            m_receive_error_reported = false;
            m_peer = sender;
        }
        return true;
    }

    void report_drop(StringView reason)
    {
        if (!m_drop_reported)
        {
            m_drop_reported = true;
            DUCTA_LOG_WARNING("{}: a UDP datagram is lost ({}); the next losses are not logged until a send is "
                              "successful",
                              m_name, reason);
        }
    }

private:
    UDPSocket m_socket;
    Address m_destination;
    Address m_peer;
    StringView m_name;
    bool m_drop_reported = false;
    bool m_receive_error_reported = false;
};

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_UDP_TRANSPORT_HPP
