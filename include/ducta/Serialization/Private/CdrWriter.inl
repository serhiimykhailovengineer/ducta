/**
 * @file CdrWriter.inl
 * @brief Implementation of CdrWriter
 */

#ifndef DUCTA_SERIALIZATION_CDR_WRITER_INL
#define DUCTA_SERIALIZATION_CDR_WRITER_INL

#include "ducta/Serialization/CdrWriter.hpp"

#include <string.h>

namespace ducta {
namespace Serialization {

namespace Private {

/* Encapsulation header: CDR, little endian, no options */
constexpr uint8_t cdr_le_header[4] = {0x00, 0x01, 0x00, 0x00};
constexpr size_t cdr_header_size = sizeof(cdr_le_header);

/* Bits of a float as an unsigned integer of the same size */
template <class Unsigned, class Float>
Unsigned float_bits(Float value)
{
    static_assert(sizeof(Unsigned) == sizeof(Float), "float_bits: sizes must match");
    Unsigned bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

} // namespace Private

inline CdrWriter::CdrWriter(Bytes& buffer)
    : m_buffer(buffer)
{
    m_buffer.clear();
    uint8_t* const header = reserve(Private::cdr_header_size);
    if (header != nullptr)
    {
        memcpy(header, Private::cdr_le_header, Private::cdr_header_size);
    }
}

inline uint8_t* CdrWriter::reserve(size_t count)
{
    if (m_overflowed)
    {
        return nullptr;
    }
    size_t const size = m_buffer.size();
    if (count > m_buffer.max_size() - size)
    {
        m_overflowed = true;
        return nullptr;
    }
    m_buffer.resize(size + count);
    return m_buffer.data() + size;
}

inline void CdrWriter::align(size_t alignment)
{
    size_t const offset = (m_buffer.size() - Private::cdr_header_size) % alignment;
    if (offset == 0)
    {
        return;
    }
    size_t const padding = alignment - offset;
    uint8_t* const bytes = reserve(padding);
    if (bytes != nullptr)
    {
        memset(bytes, 0, padding);
    }
}

template <class Unsigned>
void CdrWriter::write_little_endian(Unsigned value)
{
    align(sizeof(Unsigned));
    uint8_t* const bytes = reserve(sizeof(Unsigned));
    if (bytes == nullptr)
    {
        return;
    }
    // Byte by byte: the same on little and big endian hosts
    for (size_t i = 0; i < sizeof(Unsigned); ++i)
    {
        bytes[i] = static_cast<uint8_t>(value >> (8 * i));
    }
}

inline void CdrWriter::write(bool value)
{
    write(static_cast<uint8_t>(value ? 1 : 0));
}

inline void CdrWriter::write(char value)
{
    write(static_cast<uint8_t>(value));
}

inline void CdrWriter::write(int8_t value)
{
    write(static_cast<uint8_t>(value));
}

inline void CdrWriter::write(uint8_t value)
{
    write_little_endian<uint8_t>(value);
}

inline void CdrWriter::write(int16_t value)
{
    write_little_endian<uint16_t>(static_cast<uint16_t>(value));
}

inline void CdrWriter::write(uint16_t value)
{
    write_little_endian<uint16_t>(value);
}

inline void CdrWriter::write(int32_t value)
{
    write_little_endian<uint32_t>(static_cast<uint32_t>(value));
}

inline void CdrWriter::write(uint32_t value)
{
    write_little_endian<uint32_t>(value);
}

inline void CdrWriter::write(int64_t value)
{
    write_little_endian<uint64_t>(static_cast<uint64_t>(value));
}

inline void CdrWriter::write(uint64_t value)
{
    write_little_endian<uint64_t>(value);
}

inline void CdrWriter::write(float value)
{
    write_little_endian<uint32_t>(Private::float_bits<uint32_t>(value));
}

inline void CdrWriter::write(double value)
{
    write_little_endian<uint64_t>(Private::float_bits<uint64_t>(value));
}

inline void CdrWriter::write(StringView value)
{
    write(static_cast<uint32_t>(value.size() + 1));
    uint8_t* const bytes = reserve(value.size() + 1);
    if (bytes == nullptr)
    {
        return;
    }
    if (!value.empty())
    {
        memcpy(bytes, value.data(), value.size());
    }
    bytes[value.size()] = 0;
}

inline void CdrWriter::write(char const* value)
{
    write(value != nullptr ? StringView{value} : StringView{});
}

template <class Enum, ::ducta::enable_if_t<::ducta::is_enum<Enum>::value, int>>
void CdrWriter::write(Enum value)
{
    static_assert(
        sizeof(Enum) == 1 || sizeof(Enum) == 2 || sizeof(Enum) == 4 || sizeof(Enum) == 8,
        "CdrWriter: unsupported enumeration size");
    if constexpr (sizeof(Enum) == 1)
    {
        write(static_cast<uint8_t>(value));
    }
    else if constexpr (sizeof(Enum) == 2)
    {
        write(static_cast<uint16_t>(value));
    }
    else if constexpr (sizeof(Enum) == 4)
    {
        write(static_cast<uint32_t>(value));
    }
    else
    {
        write(static_cast<uint64_t>(value));
    }
}

template <class T, ::ducta::enable_if_t<is_serializable_v<T>, int>>
void CdrWriter::write(T const& value)
{
    Serializer<T>::serialize(*this, value);
}

template <class T, size_t N>
void CdrWriter::write(Array<T, N> const& values)
{
    for (T const& value : values)
    {
        write(value);
    }
}

template <class T>
void CdrWriter::write_sequence(Span<T const> values)
{
    write(static_cast<uint32_t>(values.size()));
    for (T const& value : values)
    {
        write(value);
    }
}

inline void CdrWriter::write_bytes(Span<uint8_t const> bytes)
{
    write(static_cast<uint32_t>(bytes.size()));
    uint8_t* const data = reserve(bytes.size());
    if (data != nullptr && !bytes.empty())
    {
        memcpy(data, bytes.data(), bytes.size());
    }
}

inline void CdrWriter::write_time(Chrono::TimestampUS timestamp)
{
    int64_t const microseconds = static_cast<int64_t>(timestamp.count());
    int64_t seconds = microseconds / 1000000;
    int64_t remainder = microseconds % 1000000;
    if (remainder < 0) // before 1970: nanosec stays positive
    {
        remainder += 1000000;
        --seconds;
    }
    write(static_cast<int32_t>(seconds));
    write(static_cast<uint32_t>(remainder * 1000));
}

} // namespace Serialization
} // namespace ducta

#endif // DUCTA_SERIALIZATION_CDR_WRITER_INL
