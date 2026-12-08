#ifndef DUCTA_STREAM_WRITER_HPP
#define DUCTA_STREAM_WRITER_HPP

#include "ducta/Core/Concepts.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"

namespace ducta {
namespace Stream {

/* A writer sends one packet in each call. */
class Writer
{
public:
    enum class Format : uint8_t
    {
        Default,
        Binary,
        Text
    };

    template <class Node>
        requires ducta::MutableProvider<Node, Writer> && requires(Node& node, Span<uint8_t const> packet) {
            { node.write(packet) } -> std::same_as<void>;
        }
    explicit Writer(Node& node) noexcept;

    void write(Span<uint8_t const> packet) const;
    bool supports_format(Format format) const noexcept;
    /* False if the provider cannot use the format. */
    bool write(Span<uint8_t const> packet, Format format) const;

private:
    void* m_object;
    void (*m_write)(void*, Span<uint8_t const>);
    void (*m_write_with_format)(void*, Span<uint8_t const>, bool) = nullptr;
};

} // namespace Stream
} // namespace ducta

#include "ducta/Stream/Private/Writer.inl"

#endif // DUCTA_STREAM_WRITER_HPP
