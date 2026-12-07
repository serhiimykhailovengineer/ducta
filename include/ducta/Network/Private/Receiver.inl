/**
 * @file Receiver.inl
 * @brief Implementation of Receiver
 */

#ifndef DUCTA_NETWORK_RECEIVER_INL
#define DUCTA_NETWORK_RECEIVER_INL

#include "ducta/Network/Receiver.hpp"

namespace ducta {
namespace Network {

inline Receiver::Receiver(Config const& config)
    : m_config(config)
{
}

inline Expected<void, Error> Receiver::init()
{
    m_inbox.clear();

    Private::TransportSettings settings;
    settings.protocol = StringView{m_config.protocol.data(), m_config.protocol.size()};
    settings.host = StringView{m_config.host.data(), m_config.host.size()};
    settings.port = m_config.port;
    settings.local_port = m_config.local_port;
    settings.retry_frames = m_config.retry_frames;
    settings.path = StringView{m_config.path.data(), m_config.path.size()};
    settings.subprotocol = StringView{m_config.subprotocol.data(), m_config.subprotocol.size()};
    settings.name = StringView{"Receiver"};
    settings.segment = StringView{m_config.name.data(), m_config.name.size()};
    return Private::open_transport(m_transport, settings);
}

inline void Receiver::iterate()
{
    Private::Transport* const transport = m_transport.get();
    if (transport == nullptr)
    {
        return;
    }

    transport->poll();

    m_inbox.clear();
    transport->receive(m_inbox);
    if (!m_inbox.empty())
    {
        received.set(m_inbox.pieces());
    }

    link.set(m_config.protocol == "shm" ? nullptr : transport);
}

inline void Receiver::release()
{
    if (m_transport.get() != nullptr)
    {
        m_transport.get()->close();
    }
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_RECEIVER_INL
