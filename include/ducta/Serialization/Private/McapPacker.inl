#ifndef DUCTA_SERIALIZATION_MCAP_PACKER_INL
#define DUCTA_SERIALIZATION_MCAP_PACKER_INL

#include <cstring>

#include "ducta/Serialization/McapPacker.hpp"
#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Serialization {
namespace Private {

inline constexpr size_t mcap_record_header_bytes = 9;
inline constexpr size_t mcap_message_header_bytes = 31;
inline constexpr size_t mcap_schema_name_offset = 15;
inline constexpr size_t mcap_channel_topic_offset = 17;
inline constexpr size_t mcap_schema_fixed_bytes = 30;
inline constexpr size_t mcap_channel_fixed_bytes = 28;

inline void put_uint(uint8_t* next, uint64_t value, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i)
    {
        next[i] = static_cast<uint8_t>(value);
        value >>= 8;
    }
}

inline uint64_t get_uint(uint8_t const* next, size_t bytes)
{
    uint64_t value = 0;
    for (size_t i = bytes; i != 0; --i)
    {
        value = (value << 8) | next[i - 1];
    }
    return value;
}

inline uint8_t* put_record(uint8_t* next, uint8_t opcode, size_t size)
{
    *next = opcode;
    put_uint(next + 1, size - mcap_record_header_bytes, 8);
    return next + mcap_record_header_bytes;
}

inline uint8_t* put_string(uint8_t* next, StringView value)
{
    put_uint(next, value.size(), 4);
    if (!value.empty())
    {
        std::memcpy(next + 4, value.data(), value.size());
    }
    return next + 4 + value.size();
}

inline size_t record_size(uint8_t const* next)
{
    return mcap_record_header_bytes + static_cast<size_t>(get_uint(next + 1, 8));
}

} // namespace Private

inline McapPacker::McapPacker(Config const& config)
    : m_config(config)
{
}

inline Expected<void, Error> McapPacker::init()
{
    if (m_registration_error != nullptr)
    {
        return Unexpected<Error>{Error{m_registration_error}};
    }
    return {};
}

inline uint16_t McapPacker::find_channel(StringView topic) const
{
    for (size_t i = 0; i < m_channels.size(); ++i)
    {
        auto const* record = m_metadata.data() + m_channels[i].record.offset;
        auto const* text = reinterpret_cast<char const*>(record + Private::mcap_channel_topic_offset);
        if (StringView{text, static_cast<size_t>(Private::get_uint(record + 13, 4))} == topic)
        {
            return static_cast<uint16_t>(i + 1);
        }
    }
    return 0;
}

inline uint16_t McapPacker::add_channel(ChannelRegistration const& registration)
{
    using namespace Private;

    uint16_t schema_id = 0;
    for (size_t i = 0; i < m_schemas.size(); ++i)
    {
        auto const& schema = m_schemas[i];
        auto const* name = reinterpret_cast<char const*>(
            m_metadata.data() + schema.record.offset + mcap_schema_name_offset);
        if (StringView{name, schema.name_size} == registration.schema_name)
        {
            schema_id = static_cast<uint16_t>(i + 1);
            break;
        }
    }

    uint64_t const schema_bytes = schema_id != 0 ? 0 :
        uint64_t{mcap_schema_fixed_bytes} + registration.schema_name.size() + registration.schema.size();
    uint64_t const channel_bytes = uint64_t{mcap_channel_fixed_bytes} + registration.topic.size();
    if (schema_bytes > m_config.max_packet_bytes || channel_bytes > m_config.max_packet_bytes)
    {
        m_registration_error = "An MCAP announcement exceeds max_packet_bytes";
        return 0;
    }
    if (m_channels.size() == 65535 || m_channels.size() == m_channels.max_size())
    {
        m_registration_error = "The MCAP channel table is full";
        return 0;
    }
    if (schema_bytes + channel_bytes > m_metadata.max_size() - m_metadata.size())
    {
        m_registration_error = "The MCAP announcements exceed DUCTA_MCAP_FRAME_BYTES";
        return 0;
    }

    size_t offset = m_metadata.size();
    m_metadata.resize(offset + static_cast<size_t>(schema_bytes + channel_bytes));
    if (schema_bytes != 0)
    {
        schema_id = static_cast<uint16_t>(m_schemas.size() + 1);
        auto* next = put_record(m_metadata.data() + offset, 0x03, static_cast<size_t>(schema_bytes));
        put_uint(next, schema_id, 2);
        next = put_string(next + 2, registration.schema_name);
        next = put_string(next, "ros2msg");
        put_string(next, registration.schema);
        m_schemas.push_back(Schema{{offset, static_cast<size_t>(schema_bytes)}, registration.schema_name.size()});
        offset += static_cast<size_t>(schema_bytes);
    }

    auto const channel_id = static_cast<uint16_t>(m_channels.size() + 1);
    auto* next = put_record(m_metadata.data() + offset, 0x04, static_cast<size_t>(channel_bytes));
    put_uint(next, channel_id, 2);
    put_uint(next + 2, schema_id, 2);
    next = put_string(next + 4, registration.topic);
    next = put_string(next, "cdr");
    put_uint(next, 0, 4);
    m_channels.push_back(Channel{{offset, static_cast<size_t>(channel_bytes)}, schema_id});
    return channel_id;
}

inline void McapPacker::OnEvent(ChannelRegistration const& registration)
{
    if (find_channel(registration.topic) == 0)
    {
        add_channel(registration);
    }
}

inline void McapPacker::start_frame()
{
    if (m_new_frame)
    {
        m_frame.clear();
        m_new_frame = false;
    }
}

inline void McapPacker::report_frame_drop()
{
    if (!m_frame_drop_reported)
    {
        m_frame_drop_reported = true;
        DUCTA_LOG_WARNING("McapPacker: A message exceeds the frame capacity. The node drops the message.");
    }
}

inline void McapPacker::OnEvent(SerializedMessage const& message)
{
    using namespace Private;
    start_frame();

    auto channel_id = find_channel(message.topic);
    if (channel_id == 0)
    {
        auto const* startup_error = m_registration_error;
        channel_id = add_channel(ChannelRegistration{message.topic, message.schema_name, message.schema});
        m_registration_error = startup_error;
        if (channel_id == 0)
        {
            if (!m_channel_drop_reported)
            {
                m_channel_drop_reported = true;
                DUCTA_LOG_WARNING("McapPacker: The channel does not fit. The node drops its messages.");
            }
            return;
        }
    }

    auto& channel = m_channels[channel_id - 1];
    if (m_config.max_packet_bytes < mcap_message_header_bytes ||
        message.data.size() > m_config.max_packet_bytes - mcap_message_header_bytes)
    {
        if (!channel.large_message_reported)
        {
            channel.large_message_reported = true;
            DUCTA_LOG_WARNING("McapPacker: A message on '{}' exceeds max_packet_bytes.", message.topic);
        }
        return;
    }

    size_t const size = mcap_message_header_bytes + message.data.size();
    size_t const offset = m_frame.size();
    if (size > m_frame.max_size() - offset)
    {
        report_frame_drop();
        return;
    }
    m_frame.resize(offset + size);
    auto* next = put_record(m_frame.data() + offset, 0x05, size);
    put_uint(next, channel_id, 2);
    put_uint(next + 2, message.sequence, 4);
    if (!message.data.empty())
    {
        std::memcpy(next + 22, message.data.data(), message.data.size());
    }
    channel.pending = true;
}

inline void McapPacker::iterate(Chrono::TimestampUS frame_start)
{
    using namespace Private;
    start_frame();
    m_new_frame = true;

    auto const interval = Chrono::TimestampUS{int64_t{m_config.announce_interval_ms} * 1000};
    bool const periodic = m_have_announcement_time && interval.count() != 0 &&
                          frame_start - m_last_announcement >= interval;
    if (!m_have_announcement_time || periodic)
    {
        m_have_announcement_time = true;
        m_last_announcement = frame_start;
    }

    size_t prefix = 0;
    for (auto& channel : m_channels)
    {
        channel.pending = periodic || (channel.pending && !channel.started);
        if (channel.pending)
        {
            prefix += channel.record.size;
            m_schemas[channel.schema - 1].pending = true;
        }
    }
    for (auto const& schema : m_schemas)
    {
        if (schema.pending)
        {
            prefix += schema.record.size;
        }
    }

    size_t kept = 0;
    uint64_t const ns = frame_start.count() > 0 ? static_cast<uint64_t>(frame_start.count()) * 1000 : 0;
    for (size_t offset = 0; offset < m_frame.size();)
    {
        auto* record = m_frame.data() + offset;
        auto const size = record_size(record);
        offset += size;
        if (size > m_frame.max_size() - prefix - kept)
        {
            report_frame_drop();
            continue;
        }
        put_uint(record + 15, ns, 8);
        put_uint(record + 23, ns, 8);
        m_channels[static_cast<size_t>(get_uint(record + 9, 2)) - 1].started = true;
        if (m_frame.data() + kept != record)
        {
            std::memmove(m_frame.data() + kept, record, size);
        }
        kept += size;
    }

    m_frame.resize(prefix + kept);
    if (prefix != 0 && kept != 0)
    {
        std::memmove(m_frame.data() + prefix, m_frame.data(), kept);
    }
    size_t offset = 0;
    auto append = [&](Record const& record) {
        std::memcpy(m_frame.data() + offset, m_metadata.data() + record.offset, record.size);
        offset += record.size;
    };
    for (auto& schema : m_schemas)
    {
        if (schema.pending)
        {
            append(schema.record);
            schema.pending = false;
        }
    }
    for (auto& channel : m_channels)
    {
        if (channel.pending)
        {
            append(channel.record);
            channel.pending = false;
        }
    }

    set_packets();
}

inline void McapPacker::set_packets()
{
    m_packets.clear();
    size_t begin = 0;
    size_t end = 0;
    while (end < m_frame.size())
    {
        size_t const size = Private::record_size(m_frame.data() + end);
        if (size > m_config.max_packet_bytes - (end - begin))
        {
            m_packets.push_back(Span<uint8_t const>{m_frame.data() + begin, end - begin});
            begin = end;
        }
        end += size;
    }
    if (end != begin)
    {
        m_packets.push_back(Span<uint8_t const>{m_frame.data() + begin, end - begin});
        packets.set(Packets{m_packets.data(), m_packets.size()});
    }
}

inline void McapPacker::release()
{
    m_metadata.clear();
    m_frame.clear();
    m_schemas.clear();
    m_channels.clear();
    m_packets.clear();
    m_registration_error = nullptr;
    m_have_announcement_time = false;
    m_new_frame = true;
    m_frame_drop_reported = false;
    m_channel_drop_reported = false;
}

} // namespace Serialization
} // namespace ducta

#endif // DUCTA_SERIALIZATION_MCAP_PACKER_INL
