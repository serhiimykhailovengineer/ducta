/**
 * @file Sender.inl
 * @brief Implementation of Sender
 */

#ifndef DUCTA_NETWORK_SENDER_INL
#define DUCTA_NETWORK_SENDER_INL

#include "ducta/Network/Sender.hpp"

#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Network {

inline Sender::Sender(Config const& config)
    : m_config(config)
{
}

inline Expected<void, Error> Sender::init()
{
    m_link = nullptr;
    m_no_link_reported = false;
    m_transport.reset();

    if (m_config.protocol.empty())
    {
        return {};
    }

    Private::TransportSettings settings;
    settings.protocol = StringView{m_config.protocol.data(), m_config.protocol.size()};
    settings.host = StringView{m_config.host.data(), m_config.host.size()};
    settings.port = m_config.port;
    settings.local_port = m_config.local_port;
    settings.retry_frames = m_config.retry_frames;
    settings.path = StringView{m_config.path.data(), m_config.path.size()};
    settings.subprotocol = StringView{m_config.subprotocol.data(), m_config.subprotocol.size()};
    settings.name = StringView{"Sender"};
    settings.segment = StringView{m_config.name.data(), m_config.name.size()};
    settings.ring_capacity = m_config.capacity;
    settings.shm_writer = true;
    return Private::open_transport(m_transport, settings);
}

inline void Sender::iterate()
{
    Private::Transport* const own = m_transport.get();
    if (own != nullptr)
    {
        own->poll();
        own->discard();
    }

    if (link.ready())
    {
        m_link = link.value();
    }

    if (!send.ready())
    {
        return;
    }
    auto const packet_list = send.value();
    if (packet_list.empty())
    {
        return;
    }

    Link* const target = own != nullptr ? own : m_link;
    if (target == nullptr)
    {
        if (!m_no_link_reported)
        {
            m_no_link_reported = true;
            DUCTA_LOG_WARNING("Sender: bytes are dropped: connect the input link to a Receiver, or set a protocol");
        }
        return;
    }
    auto const format = m_config.format == "text" ? Link::Format::Text : Link::Format::Binary;
    for (auto const& packet : packet_list)
    {
        target->send(packet, format);
    }
}

inline void Sender::release()
{
    if (m_transport.get() != nullptr)
    {
        m_transport.get()->close();
    }
    m_link = nullptr;
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_SENDER_INL
