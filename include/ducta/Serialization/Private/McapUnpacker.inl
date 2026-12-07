#ifndef DUCTA_SERIALIZATION_MCAP_UNPACKER_INL
#define DUCTA_SERIALIZATION_MCAP_UNPACKER_INL

#include <cstring>

#include "ducta/Serialization/McapUnpacker.hpp"

namespace ducta {
namespace Serialization {
namespace Private {

inline constexpr size_t mcap_input_header_bytes = 9;

inline uint64_t read_mcap_uint(uint8_t const* bytes, size_t count)
{
    uint64_t value = 0;
    for (size_t i = count; i != 0; --i)
    {
        value = (value << 8) | bytes[i - 1];
    }
    return value;
}

inline bool read_mcap_string(Span<uint8_t const>& bytes, StringView& text)
{
    if (bytes.size() < 4)
    {
        return false;
    }
    size_t const size = static_cast<size_t>(read_mcap_uint(bytes.data(), 4));
    bytes = bytes.subspan(4);
    if (size > bytes.size())
    {
        return false;
    }
    text = StringView{reinterpret_cast<char const*>(bytes.data()), size};
    bytes = bytes.subspan(size);
    return true;
}

struct McapSchemaFields
{
    StringView name;
    StringView encoding;
    StringView schema;
};

struct McapChannelFields
{
    uint16_t schema;
    StringView topic;
    StringView encoding;
};

inline bool read_mcap_schema(Span<uint8_t const> bytes, McapSchemaFields& fields)
{
    bytes = bytes.subspan(2);
    return read_mcap_string(bytes, fields.name) && read_mcap_string(bytes, fields.encoding) &&
           fields.encoding == "ros2msg" && read_mcap_string(bytes, fields.schema) && bytes.empty();
}

inline bool read_mcap_channel(Span<uint8_t const> bytes, McapChannelFields& fields)
{
    fields.schema = static_cast<uint16_t>(read_mcap_uint(bytes.data() + 2, 2));
    bytes = bytes.subspan(4);
    return fields.schema != 0 && read_mcap_string(bytes, fields.topic) &&
           read_mcap_string(bytes, fields.encoding) && fields.encoding == "cdr" &&
           bytes.size() == 4 && read_mcap_uint(bytes.data(), 4) == 0;
}

} // namespace Private

inline bool McapUnpacker::init()
{
    release();
    return m_partial.max_size() >= Private::mcap_input_header_bytes;
}

inline void McapUnpacker::iterate()
{
    if (received.ready())
    {
        for (auto const& item : received.value())
        {
            consume(item);
        }
    }
}

inline void McapUnpacker::consume(Span<uint8_t const> bytes)
{
    using namespace Private;
    auto append = [&](size_t limit) {
        size_t const size = bytes.size() < limit ? bytes.size() : limit;
        if (size != 0)
        {
            size_t const offset = m_partial.size();
            m_partial.resize(offset + size);
            std::memcpy(m_partial.data() + offset, bytes.data(), size);
            bytes = bytes.subspan(size);
        }
    };

    while (!bytes.empty())
    {
        if (m_skip != 0)
        {
            size_t const count = bytes.size() < m_skip ? bytes.size() : m_skip;
            bytes = bytes.subspan(count);
            m_skip -= count;
            continue;
        }
        if (m_partial.size() < mcap_input_header_bytes)
        {
            append(mcap_input_header_bytes - m_partial.size());
            if (m_partial.size() != mcap_input_header_bytes)
            {
                return;
            }
        }

        uint8_t const opcode = m_partial[0];
        uint64_t const length = read_mcap_uint(m_partial.data() + 1, 8);
        size_t minimum = 0;
        switch (opcode)
        {
            case 3: minimum = 21; break;
            case 4: minimum = 19; break;
            case 5: minimum = 22; break;
        }
        if (minimum == 0 || length < minimum || length > 0xffffffffu - mcap_input_header_bytes)
        {
            m_partial.clear();
            return;
        }

        size_t const record_bytes = static_cast<size_t>(length) + mcap_input_header_bytes;
        if (record_bytes > m_partial.max_size())
        {
            m_partial.clear();
            m_skip = static_cast<size_t>(length);
            continue;
        }

        append(record_bytes - m_partial.size());
        if (m_partial.size() != record_bytes)
        {
            return;
        }
        decode(opcode, Span<uint8_t const>{m_partial.data() + mcap_input_header_bytes,
                                         static_cast<size_t>(length)});
        m_partial.clear();
    }
}

inline void McapUnpacker::decode(uint8_t opcode, Span<uint8_t const> content)
{
    using namespace Private;
    uint16_t const id = static_cast<uint16_t>(read_mcap_uint(content.data(), 2));
    if (id == 0)
    {
        return;
    }
    if (opcode == 3)
    {
        McapSchemaFields fields;
        if (read_mcap_schema(content, fields))
        {
            save(m_schemas, id, content);
        }
        return;
    }
    if (opcode == 4)
    {
        McapChannelFields fields{};
        if (read_mcap_channel(content, fields))
        {
            save(m_channels, id, content);
        }
        return;
    }

    auto const channel = find(m_channels, id);
    if (channel.empty())
    {
        return;
    }
    McapChannelFields channel_fields{};
    if (!read_mcap_channel(channel, channel_fields))
    {
        return;
    }
    auto const schema = find(m_schemas, channel_fields.schema);
    McapSchemaFields schema_fields;
    if (schema.empty() || !read_mcap_schema(schema, schema_fields))
    {
        return;
    }
    auto const sequence = static_cast<uint32_t>(read_mcap_uint(content.data() + 2, 4));
    auto const publish_time = static_cast<int64_t>(read_mcap_uint(content.data() + 14, 8) / 1000);
    message(SerializedMessage{
        channel_fields.topic, schema_fields.name, schema_fields.encoding, schema_fields.schema,
        channel_fields.encoding, sequence, Chrono::TimestampUS{publish_time}, content.subspan(22)});
}

inline Span<uint8_t const> McapUnpacker::find(Table const& table, uint16_t id) const
{
    for (auto const& record : table)
    {
        if (record.id == id)
        {
            return {m_metadata.data() + record.offset, record.size};
        }
    }
    return {};
}

inline void McapUnpacker::save(Table& table, uint16_t id, Span<uint8_t const> content)
{
    Record* previous = nullptr;
    for (auto& record : table)
    {
        if (record.id == id)
        {
            previous = &record;
            break;
        }
    }

    size_t const old_size = previous != nullptr ? previous->size : 0;
    if (content.size() > m_metadata.max_size() - (m_metadata.size() - old_size) ||
        (previous == nullptr && table.size() == table.max_size()))
    {
        return;
    }
    if (previous != nullptr && old_size == content.size())
    {
        std::memcpy(m_metadata.data() + previous->offset, content.data(), content.size());
        return;
    }
    if (previous != nullptr)
    {
        size_t const offset = previous->offset;
        size_t const next = offset + old_size;
        std::memmove(m_metadata.data() + offset, m_metadata.data() + next, m_metadata.size() - next);
        m_metadata.resize(m_metadata.size() - old_size);
        for (auto* records : {&m_schemas, &m_channels})
        {
            for (auto& record : *records)
            {
                if (record.offset > offset)
                {
                    record.offset -= old_size;
                }
            }
        }
    }

    size_t const offset = m_metadata.size();
    m_metadata.resize(offset + content.size());
    std::memcpy(m_metadata.data() + offset, content.data(), content.size());
    Record const record{id, offset, content.size()};
    if (previous != nullptr)
    {
        *previous = record;
    }
    else
    {
        table.push_back(record);
    }
}

inline void McapUnpacker::release()
{
    m_schemas.clear();
    m_channels.clear();
    m_metadata.clear();
    m_partial.clear();
    m_skip = 0;
}

} // namespace Serialization
} // namespace ducta

#endif // DUCTA_SERIALIZATION_MCAP_UNPACKER_INL
