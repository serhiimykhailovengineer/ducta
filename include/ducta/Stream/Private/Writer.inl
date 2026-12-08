#ifndef DUCTA_STREAM_WRITER_INL
#define DUCTA_STREAM_WRITER_INL

#include "ducta/Stream/Writer.hpp"

namespace ducta {
namespace Stream {
template <class Node>
    requires ducta::MutableProvider<Node, Writer> && requires(Node& node, Span<uint8_t const> packet) {
        { node.write(packet) } -> std::same_as<void>;
    }
Writer::Writer(Node& node) noexcept
    : m_object{&node}
    , m_write{+[](void* object, Span<uint8_t const> packet) {
        static_cast<Node*>(object)->write(packet);
    }}
{
}

inline void Writer::write(Span<uint8_t const> packet) const
{
    m_write(m_object, packet);
}

} // namespace Stream
} // namespace ducta

#endif // DUCTA_STREAM_WRITER_INL
