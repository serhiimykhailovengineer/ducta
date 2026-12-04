/**
 * @file UDPSender.inl
 * @brief Implementation of UDPSender
 */

#ifndef DUCTA_NETWORK_UDP_SENDER_INL
#define DUCTA_NETWORK_UDP_SENDER_INL

#include "ducta/Network/UDPSender.hpp"

#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Network {

inline UDPSender::UDPSender(Config const& config)
    : m_config(config)
{
}

inline Expected<void, Error> UDPSender::init()
{
    m_send_error_reported = false;

    auto destination = Address::resolve(StringView{m_config.host.data(), m_config.host.size()}, m_config.port);
    if (!destination)
    {
        return Unexpected<Error>{destination.error()};
    }
    m_destination = *destination;

    auto opened = m_socket.open();
    if (!opened)
    {
        return opened;
    }

    auto const text = m_destination.to_string();
    DUCTA_LOG_INFO("UDPSender: sends to {}", StringView{text.data(), text.size()});
    return {};
}

inline void UDPSender::iterate()
{
    if (!m_socket.is_open() || !send.ready())
    {
        return;
    }

    auto sent = m_socket.send_to(send.value(), m_destination);
    if (sent)
    {
        if (m_send_error_reported)
        {
            m_send_error_reported = false;
            auto const destination = m_destination.to_string();
            DUCTA_LOG_INFO("UDPSender {}: sends again", StringView{destination.data(), destination.size()});
        }
        return;
    }

    if (!m_send_error_reported)
    {
        m_send_error_reported = true;
        auto const destination = m_destination.to_string();
        auto const& text = sent.error().message;
        DUCTA_LOG_ERROR("UDPSender {}: a datagram is lost ({}); the next errors are not logged until a send is "
                        "successful",
                        StringView{destination.data(), destination.size()}, StringView{text.data(), text.size()});
    }
}

inline void UDPSender::release()
{
    m_socket.close();
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_UDP_SENDER_INL
