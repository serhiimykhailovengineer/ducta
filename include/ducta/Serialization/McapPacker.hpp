#ifndef DUCTA_SERIALIZATION_MCAP_PACKER_HPP
#define DUCTA_SERIALIZATION_MCAP_PACKER_HPP

#include "ducta/Configuration/DefineConfig.hpp"
#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Vector.hpp"
#include "ducta/IO/DefineOutputs.hpp"
#include "ducta/IO/TOutput.hpp"
#include "ducta/Serialization/ChannelRegistration.hpp"
#include "ducta/Serialization/SerializedMessage.hpp"

namespace ducta {
namespace Serialization {

struct McapPackerConfig
{
    uint32_t max_packet_bytes = 1400;
    uint32_t announce_interval_ms = 1000;
};

/* Put this node after the serializer nodes and before the WriterNode. */
class McapPacker
{
public:
    using Config = McapPackerConfig;
    using SupportedEvents = EventList<SerializedMessage, ChannelRegistration>;
    using Packets = Span<Span<uint8_t const> const>;

    IO::TOutput<Packets> packets;

    explicit McapPacker(Config const& config);
    Expected<void, Error> init();
    void OnEvent(ChannelRegistration const& registration);
    void OnEvent(SerializedMessage const& message);
    void iterate(Chrono::TimestampUS frame_start);
    void release();

private:
    using Buffer = Vector<uint8_t, DUCTA_MCAP_FRAME_BYTES>;

    struct Record
    {
        size_t offset;
        size_t size;
    };

    struct Schema
    {
        Record record;
        size_t name_size;
        bool pending = false;
    };

    struct Channel
    {
        Record record;
        uint16_t schema;
        bool started = false;
        bool pending = false;
        bool large_message_reported = false;
    };

    uint16_t find_channel(StringView topic) const;
    uint16_t add_channel(ChannelRegistration const& registration);
    void start_frame();
    void report_frame_drop();
    void set_packets();

    Config m_config;
    Buffer m_metadata;
    Buffer m_frame;
    Vector<Schema, DUCTA_MCAP_MAX_CHANNELS> m_schemas;
    Vector<Channel, DUCTA_MCAP_MAX_CHANNELS> m_channels;
    Vector<Span<uint8_t const>, DUCTA_MCAP_FRAME_BYTES / 28> m_packets;
    char const* m_registration_error = nullptr;
    Chrono::TimestampUS m_last_announcement{0};
    bool m_have_announcement_time = false;
    bool m_new_frame = true;
    bool m_frame_drop_reported = false;
    bool m_channel_drop_reported = false;
};

} // namespace Serialization
} // namespace ducta

DEFINE_CONFIG(ducta::Serialization::McapPackerConfig,
    ("max_packet_bytes", max_packet_bytes),
    ("announce_interval_ms", announce_interval_ms)
);

DEFINE_CONFIG_RULES(ducta::Serialization::McapPackerConfig,
    ("max_packet_bytes", config.max_packet_bytes >= 64, "must be at least 64")
);

DEFINE_NODE_OUTPUTS(ducta::Serialization::McapPacker, ("packets", packets));

#include "ducta/Serialization/Private/McapPacker.inl"

#endif // DUCTA_SERIALIZATION_MCAP_PACKER_HPP
