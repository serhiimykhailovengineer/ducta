#ifndef DUCTA_STREAM_READER_HPP
#define DUCTA_STREAM_READER_HPP

#include "ducta/Core/Concepts.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/StringView.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"

namespace ducta {
namespace Stream {

/* Reads packet batches or bytes from a provider. */
class Reader
{
public:
    using Packets = Span<Span<uint8_t const> const>;
    using ReadPackets = Packets (*)(void*);
    using PeekBytes = Span<uint8_t const> (*)(void*);
    using ConsumeBytes = void (*)(void*, size_t);

    template <class Node>
        requires ducta::MutableProvider<Node, Reader> &&
            (requires(Node& node) { { node.read() } -> std::same_as<Reader::Packets>; } ||
             requires(Node& node, size_t count) {
                 { node.peek() } -> std::same_as<Span<uint8_t const>>;
                 { node.consume(count) } -> std::same_as<void>;
             })
    explicit Reader(Node& node) noexcept;

    struct ReadUntilResult
    {
        size_t bytes_read;
        bool delimiter_found;
    };

    /* The provider owns the packet bytes. */
    Packets read() const;
    /* Copy up to output.size() bytes. The call does not wait. */
    Expected<size_t, Error> read(Span<uint8_t> output) const;
    /* Copy bytes before delimiter. Consume the delimiter if found. The call does not wait. */
    Expected<ReadUntilResult, Error> read_until(Span<uint8_t> output, uint8_t delimiter) const;
    /* Keep an incomplete delimiter in the provider until more bytes are ready. */
    Expected<ReadUntilResult, Error> read_until(Span<uint8_t> output, StringView delimiter) const;

private:
    void* m_object;
    ReadPackets m_read_packets;
    PeekBytes m_peek = nullptr;
    ConsumeBytes m_consume = nullptr;
};

} // namespace Stream
} // namespace ducta

#include "ducta/Stream/Private/Reader.inl"

#endif // DUCTA_STREAM_READER_HPP
