/**
 * @file SerializerNode.hpp
 * @brief Node that serializes a value into a SerializedMessage event (CDR)
 *
 * One node per serialized output: its input `value` is connected to the output, each new value
 * is written with Serializer<T> and emitted as the event `message` to every node handling
 * SerializedMessage (transports: MCAP file, UDP...). Declared for a type with
 *
 *     DUCTA_DECLARE_SERIALIZER_NODE(CdrChannels, Messages::Channels);
 *
 *     "cdr_channels": { "type": "CdrChannels", "config": { "topic": "channels" } }
 *     { "channel_mapping.channels": "cdr_channels.value" }
 *
 * With the embedded backend a message has at most DUCTA_MAX_SERIALIZED_BYTES; a larger one is
 * dropped and logged (once), the pipeline goes on.
 */

#ifndef DUCTA_SERIALIZATION_SERIALIZER_NODE_HPP
#define DUCTA_SERIALIZATION_SERIALIZER_NODE_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/String.hpp"

#include "ducta/Chrono/Chrono.hpp"

#include "ducta/Configuration/DefineConfig.hpp"

#include "ducta/IO/EventRef.hpp"
#include "ducta/IO/InputRef.hpp"
#include "ducta/IO/TEvent.hpp"
#include "ducta/IO/TInput.hpp"

#include "ducta/Pipeline/DeclareNode.hpp"

#include "ducta/Serialization/CdrWriter.hpp"
#include "ducta/Serialization/ChannelRegistration.hpp"
#include "ducta/Serialization/SerializedMessage.hpp"
#include "ducta/Serialization/Serializer.hpp"

namespace ducta {
namespace Serialization {

struct SerializerConfig
{
    /* Channel of the messages, e.g. "channels" */
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> topic;
};

template <class T>
class SerializerNode
{
    static_assert(is_serializable_v<T>, "SerializerNode: T needs a Serializer<T> (Serializer.hpp)");

public:
    using Config = SerializerConfig;

public:
    IO::TInput<T const&> value;
    IO::TEvent<SerializedMessage> message;
    IO::TEvent<ChannelRegistration> registration;

public:
    explicit SerializerNode(Config const& config);

    void init();
    void iterate(Chrono::TimestampUS frame_start);
    void release();

private:
    Config m_config;
    Bytes m_buffer;
    uint32_t m_sequence = 0;
    bool m_overflow_reported = false;
};

} // namespace Serialization
} // namespace ducta

DEFINE_CONFIG(ducta::Serialization::SerializerConfig,
    ("topic", topic)
);

DEFINE_CONFIG_RULES(ducta::Serialization::SerializerConfig,
    ("topic", !config.topic.empty(), "must not be empty")
);

/* Ports of every SerializerNode<T> (DEFINE_NODE_INPUTS / EVENTS take one type only) */
template <class T>
struct ducta::IO::NodeInputsTraits<ducta::Serialization::SerializerNode<T>>
{
    static ::ducta::Map<::ducta::StringView, ::ducta::IO::InputRef, DUCTA_MAX_NODE_PORTS> get(
        ducta::Serialization::SerializerNode<T>& node)
    {
        return ::ducta::makeMap<::ducta::StringView, ::ducta::IO::InputRef, DUCTA_MAX_NODE_PORTS>(
            ::ducta::pair<::ducta::StringView, ::ducta::IO::InputRef>{"value", ::ducta::IO::InputRef{node.value}});
    }
};

template <class T>
struct ducta::IO::NodeEventsTraits<ducta::Serialization::SerializerNode<T>>
{
    static ::ducta::Map<::ducta::StringView, ::ducta::IO::EventRef, DUCTA_MAX_NODE_PORTS> get(
        ducta::Serialization::SerializerNode<T>& node)
    {
        return ::ducta::makeMap<::ducta::StringView, ::ducta::IO::EventRef, DUCTA_MAX_NODE_PORTS>(
            ::ducta::pair<::ducta::StringView, ::ducta::IO::EventRef>{"message", ::ducta::IO::EventRef{node.message}},
            ::ducta::pair<::ducta::StringView, ::ducta::IO::EventRef>{"registration",
                ::ducta::IO::EventRef{node.registration}});
    }
};

/* Registers SerializerNode<Type> under NodeName, e.g. (CdrChannels, Messages::Channels) */
#define DUCTA_DECLARE_SERIALIZER_NODE(NodeName, Type) \
    DECLARE_NODE(NodeName, ::ducta::Serialization::SerializerNode<Type>)

#include "ducta/Serialization/Private/SerializerNode.inl"

#endif // DUCTA_SERIALIZATION_SERIALIZER_NODE_HPP
