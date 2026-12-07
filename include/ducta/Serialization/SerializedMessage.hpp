/**
 * @file SerializedMessage.hpp
 * @brief A serialized value with what a receiver needs to decode it
 *
 * Emitted as an event by the serializer nodes, received by the transport nodes (MCAP file,
 * UDP, serial...). The fields refer to the data of the emitter: they are valid only during the
 * OnEvent call, a receiver that keeps the message copies them.
 */

#ifndef DUCTA_SERIALIZATION_SERIALIZED_MESSAGE_HPP
#define DUCTA_SERIALIZATION_SERIALIZED_MESSAGE_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/StringView.hpp"

#include "ducta/Chrono/Chrono.hpp"

#include "ducta/IO/DeclareEvent.hpp"

namespace ducta {
namespace Serialization {

struct SerializedMessage
{
    /* Channel of the message, e.g. "channels"; one schema per topic */
    StringView topic;

    /* Schema: name, encoding of its text ("ros2msg") and text */
    StringView schema_name;
    StringView schema_encoding;
    StringView schema;

    /* Encoding of data ("cdr") */
    StringView encoding;

    /* Counts the messages of the topic, from 0 */
    uint32_t sequence = 0;

    /* Start time of the frame the value was produced in */
    Chrono::TimestampUS timestamp{0};

    Span<uint8_t const> data;
};

} // namespace Serialization
} // namespace ducta

DUCTA_DECLARE_EVENT_NAME(ducta::Serialization::SerializedMessage, "SerializedMessage");

#endif // DUCTA_SERIALIZATION_SERIALIZED_MESSAGE_HPP
