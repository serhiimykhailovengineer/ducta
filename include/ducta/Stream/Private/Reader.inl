#ifndef DUCTA_STREAM_READER_INL
#define DUCTA_STREAM_READER_INL

#include <cstring>

#include "ducta/Stream/Reader.hpp"

namespace ducta {
namespace Stream {
template <class Node>
    requires ducta::MutableProvider<Node, Reader> &&
        (requires(Node& node) { { node.read() } -> std::same_as<Reader::Packets>; } ||
         requires(Node& node, size_t count) {
             { node.peek() } -> std::same_as<Span<uint8_t const>>;
             { node.consume(count) } -> std::same_as<void>;
         })
Reader::Reader(Node& node) noexcept
    : m_object(&node)
    , m_read_packets(nullptr)
{
    if constexpr (requires { { node.read() } -> std::same_as<Packets>; })
    {
        m_read_packets = +[](void* object) { return static_cast<Node*>(object)->read(); };
    }
    if constexpr (requires(size_t count) {
        { node.peek() } -> std::same_as<Span<uint8_t const>>;
        { node.consume(count) } -> std::same_as<void>;
    })
    {
        m_peek = +[](void* object) { return static_cast<Node*>(object)->peek(); };
        m_consume = +[](void* object, size_t count) { static_cast<Node*>(object)->consume(count); };
    }
}

inline Reader::Packets Reader::read() const
{
    return m_read_packets != nullptr ? m_read_packets(m_object) : Packets{};
}

inline Expected<size_t, Error> Reader::read(Span<uint8_t> output) const
{
    if (m_peek == nullptr || m_consume == nullptr)
    {
        return Unexpected<Error>{Error{"This reader cannot read a byte stream"}};
    }
    auto const available = m_peek(m_object);
    size_t const count = available.size() < output.size() ? available.size() : output.size();
    if (count != 0)
    {
        std::memcpy(output.data(), available.data(), count);
        m_consume(m_object, count);
    }
    return count;
}

inline Expected<Reader::ReadUntilResult, Error> Reader::read_until(Span<uint8_t> output, uint8_t delimiter) const
{
    return read_until(output, StringView{reinterpret_cast<char const*>(&delimiter), 1});
}

inline Expected<Reader::ReadUntilResult, Error> Reader::read_until(Span<uint8_t> output, StringView delimiter) const
{
    if (m_peek == nullptr || m_consume == nullptr)
    {
        return Unexpected<Error>{Error{"This reader cannot read a byte stream"}};
    }
    if (delimiter.empty())
    {
        return Unexpected<Error>{Error{"The delimiter must contain at least one byte"}};
    }
    auto const available = m_peek(m_object);
    size_t count = 0;
    bool found = false;
    while (count < available.size())
    {
        size_t const remaining = available.size() - count;
        size_t const compared = remaining < delimiter.size() ? remaining : delimiter.size();
        if (std::memcmp(available.data() + count, delimiter.data(), compared) == 0)
        {
            found = compared == delimiter.size();
            break;
        }
        if (count == output.size())
        {
            break;
        }
        ++count;
    }
    if (count != 0)
    {
        std::memcpy(output.data(), available.data(), count);
    }
    if (count != 0 || found)
    {
        m_consume(m_object, count + (found ? delimiter.size() : 0));
    }
    return ReadUntilResult{count, found};
}

} // namespace Stream
} // namespace ducta

#endif // DUCTA_STREAM_READER_INL
