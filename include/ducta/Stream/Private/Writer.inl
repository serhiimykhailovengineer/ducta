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
    if constexpr (requires(Node& provider, Span<uint8_t const> packet, bool text) {
        { provider.write(packet, text) } -> std::same_as<void>;
    })
    {
        m_write_with_format = +[](void* object, Span<uint8_t const> packet, bool text) {
            static_cast<Node*>(object)->write(packet, text);
        };
    }
}

inline void Writer::write(Span<uint8_t const> packet) const
{
    m_write(m_object, packet);
}

inline bool Writer::supports_format(Format format) const noexcept
{
    return format == Format::Default || m_write_with_format != nullptr;
}

inline bool Writer::write(Span<uint8_t const> packet, Format format) const
{
    if (!supports_format(format))
    {
        return false;
    }
    if (format == Format::Default)
    {
        write(packet);
    }
    else
    {
        m_write_with_format(m_object, packet, format == Format::Text);
    }
    return true;
}

} // namespace Stream
} // namespace ducta

#endif // DUCTA_STREAM_WRITER_INL
