/**
 * @file SerializerNode.inl
 * @brief Implementation of SerializerNode
 */

#ifndef DUCTA_SERIALIZATION_SERIALIZER_NODE_INL
#define DUCTA_SERIALIZATION_SERIALIZER_NODE_INL

#include "ducta/Serialization/SerializerNode.hpp"

#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Serialization {

template <class T>
SerializerNode<T>::SerializerNode(Config const& config)
    : m_config(config)
{
}

template <class T>
void SerializerNode<T>::init()
{
    m_sequence = 0;
    m_overflow_reported = false;
    registration(ChannelRegistration{
        StringView{m_config.topic.data(), m_config.topic.size()}, Serializer<T>::name(), Serializer<T>::schema()});
}

template <class T>
void SerializerNode<T>::iterate(Chrono::TimestampUS frame_start)
{
    if (!value.ready())
    {
        return;
    }

    CdrWriter writer{m_buffer};
    writer.write(value.value());
    if (writer.overflowed())
    {
        if (!m_overflow_reported)
        {
            m_overflow_reported = true;
            DUCTA_LOG_ERROR(
                "Serializer '{}': a message does not fit in DUCTA_MAX_SERIALIZED_BYTES ({}), dropped",
                StringView{m_config.topic.data(), m_config.topic.size()},
                static_cast<unsigned long long>(m_buffer.max_size()));
        }
        return;
    }

    SerializedMessage serialized;
    serialized.topic = StringView{m_config.topic.data(), m_config.topic.size()};
    serialized.schema_name = Serializer<T>::name();
    serialized.schema_encoding = "ros2msg";
    serialized.schema = Serializer<T>::schema();
    serialized.encoding = "cdr";
    serialized.sequence = m_sequence++;
    serialized.timestamp = frame_start;
    serialized.data = Span<uint8_t const>{m_buffer.data(), m_buffer.size()};
    message(serialized);
}

template <class T>
void SerializerNode<T>::release()
{
}

} // namespace Serialization
} // namespace ducta

#endif // DUCTA_SERIALIZATION_SERIALIZER_NODE_INL
