/**
 * @file CdrWriter.hpp
 * @brief Writes values in CDR (XCDR1, little endian), the encoding of ROS 2 messages
 *
 * The data starts with the encapsulation header CDR_LE (00 01 00 00). Every primitive is aligned
 * to its size, counted from the end of the header. Strings are a uint32 length (with the
 * terminating 0), the characters and a 0; sequences are a uint32 count and the elements; fixed
 * arrays are the elements only.
 *
 * Without exceptions and without heap with the embedded backend: the bytes go to a Vector of
 * DUCTA_MAX_SERIALIZED_BYTES; when it is full the writer stops and overflowed() is true.
 */

#ifndef DUCTA_SERIALIZATION_CDR_WRITER_HPP
#define DUCTA_SERIALIZATION_CDR_WRITER_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/TypeTraits.hpp"
#include "ducta/Core/Types/Array.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/StringView.hpp"
#include "ducta/Core/Types/Vector.hpp"

#include "ducta/Chrono/Chrono.hpp"

#include "ducta/Serialization/Serializer.hpp"

namespace ducta {
namespace Serialization {

/* Bytes of a serialized message */
using Bytes = Vector<uint8_t, DUCTA_MAX_SERIALIZED_BYTES>;

class CdrWriter
{
public:
    /* Clears the buffer and writes the encapsulation header */
    explicit CdrWriter(Bytes& buffer);

    void write(bool value);
    void write(char value);
    void write(int8_t value);
    void write(uint8_t value);
    void write(int16_t value);
    void write(uint16_t value);
    void write(int32_t value);
    void write(uint32_t value);
    void write(int64_t value);
    void write(uint64_t value);
    void write(float value);
    void write(double value);

    /* string: uint32 length with the terminating 0, the characters, 0 */
    void write(StringView value);
    void write(char const* value);

    /* An enumeration as its underlying type (a ROS 2 constant: uint8 MANUAL=0 ...) */
    template <class Enum, ::ducta::enable_if_t<::ducta::is_enum<Enum>::value, int> = 0>
    void write(Enum value);

    /* A type with a Serializer (Serializer.hpp) */
    template <class T, ::ducta::enable_if_t<is_serializable_v<T>, int> = 0>
    void write(T const& value);

    /* Fixed array (T[N] in .msg): the elements only */
    template <class T, size_t N>
    void write(Array<T, N> const& values);

    /* Sequence (T[] in .msg): uint32 count, then the elements */
    template <class T>
    void write_sequence(Span<T const> values);

    /* uint8[] in .msg (image data...): uint32 count, then the bytes at once */
    void write_bytes(Span<uint8_t const> bytes);

    /* builtin_interfaces/Time: int32 sec, uint32 nanosec */
    void write_time(Chrono::TimestampUS timestamp);

    /* The buffer is full: the data is incomplete */
    bool overflowed() const noexcept
    {
        return m_overflowed;
    }

    size_t size() const noexcept
    {
        return m_buffer.size();
    }

private:
    /* Pads with zeros to a multiple of alignment, counted from the end of the header */
    void align(size_t alignment);
    /* Reserves count bytes at the end; nullptr (and overflowed) if they do not fit */
    uint8_t* reserve(size_t count);

    template <class Unsigned>
    void write_little_endian(Unsigned value);

private:
    Bytes& m_buffer;
    bool m_overflowed = false;
};

} // namespace Serialization
} // namespace ducta

#include "ducta/Serialization/Private/CdrWriter.inl"

#endif // DUCTA_SERIALIZATION_CDR_WRITER_HPP
