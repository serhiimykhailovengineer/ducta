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
    template <class Node>
        requires ducta::MutableProvider<Node, Writer> && requires(Node& node, Span<uint8_t const> packet) {
            { node.write(packet) } -> std::same_as<void>;
        }
    explicit Writer(Node& node) noexcept;

    void write(Span<uint8_t const> packet) const;

private:
    void* m_object;
    void (*m_write)(void*, Span<uint8_t const>);
};

} // namespace Stream
} // namespace ducta

#include "ducta/Stream/Private/Writer.inl"

#endif // DUCTA_STREAM_WRITER_HPP
