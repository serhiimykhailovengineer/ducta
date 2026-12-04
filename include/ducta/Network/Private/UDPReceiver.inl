/**
 * @file UDPReceiver.inl
 * @brief Implementation of UDPReceiver
 */

#ifndef DUCTA_NETWORK_UDP_RECEIVER_INL
#define DUCTA_NETWORK_UDP_RECEIVER_INL

#include "ducta/Network/UDPReceiver.hpp"

#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Network {

namespace Private {

/* Largest payload of an IPv4 UDP datagram */
constexpr size_t kMaxUDPPayload = 65507;

} // namespace Private

inline UDPReceiver::UDPReceiver(Config const& config)
    : m_config(config)
{
}

inline Expected<void, Error> UDPReceiver::init()
{
    m_receive_error_reported = false;

#if defined(DUCTA_USE_EMBEDDED_BACKEND)
    m_buffer.resize(m_buffer.max_size());
#else
    m_buffer.resize(Private::kMaxUDPPayload);
#endif

    auto bound = m_socket.bind(Address::any(m_config.local_port));
    if (!bound)
    {
        return bound;
    }

    auto const local = m_socket.local_address();
    auto const text = local ? local->to_string() : Address::Text{};
    DUCTA_LOG_INFO("UDPReceiver: receives on {}", StringView{text.data(), text.size()});
    return {};
}

inline void UDPReceiver::iterate()
{
    if (!m_socket.is_open())
    {
        return;
    }

    Address sender;
    auto received_bytes = m_socket.receive_from(Span<uint8_t>{m_buffer.data(), m_buffer.size()}, sender,
                                                Chrono::TimestampUS{0});
    if (!received_bytes)
    {
        if (!m_receive_error_reported)
        {
            m_receive_error_reported = true;
            auto const& text = received_bytes.error().message;
            DUCTA_LOG_ERROR("UDPReceiver: receive error ({}); the next errors are not logged until a datagram "
                            "comes",
                            StringView{text.data(), text.size()});
        }
        return;
    }

    if (*received_bytes)
    {
        m_receive_error_reported = false;
        received.set(Span<uint8_t const>{m_buffer.data(), **received_bytes});
    }
}

inline void UDPReceiver::release()
{
    m_socket.close();
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_UDP_RECEIVER_INL
