#ifndef DUCTA_SERIALIZATION_MCAP_UNPACKER_HPP
#define DUCTA_SERIALIZATION_MCAP_UNPACKER_HPP

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Vector.hpp"
#include "ducta/IO/DefineEvents.hpp"
#include "ducta/IO/DefineInputs.hpp"
#include "ducta/IO/TEvent.hpp"
#include "ducta/IO/TInput.hpp"
#include "ducta/Serialization/SerializedMessage.hpp"

namespace ducta {
namespace Serialization {

/* Read the MCAP record stream from one ReaderNode. */
class McapUnpacker
{
public:
    using Received = Span<Span<uint8_t const> const>;

    IO::TInput<Received const&> received;
    IO::TEvent<SerializedMessage> message;

    bool init();
    void iterate();
    void release();

private:
    using Buffer = Vector<uint8_t, DUCTA_MCAP_FRAME_BYTES>;

    struct Record
    {
        uint16_t id;
        size_t offset;
        size_t size;
    };

    using Table = Vector<Record, DUCTA_MCAP_MAX_CHANNELS>;

    void consume(Span<uint8_t const> bytes);
    void decode(uint8_t opcode, Span<uint8_t const> content);
    void save(Table& table, uint16_t id, Span<uint8_t const> content);
    Span<uint8_t const> find(Table const& table, uint16_t id) const;

    Table m_schemas;
    Table m_channels;
    Buffer m_metadata;
    Buffer m_partial;
    size_t m_skip = 0;
};

} // namespace Serialization
} // namespace ducta

DEFINE_NODE_INPUTS(ducta::Serialization::McapUnpacker, ("received", received));
DEFINE_NODE_EVENTS(ducta::Serialization::McapUnpacker, ("message", message));

#include "ducta/Serialization/Private/McapUnpacker.inl"

#endif // DUCTA_SERIALIZATION_MCAP_UNPACKER_HPP
