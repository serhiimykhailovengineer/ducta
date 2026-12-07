#include <gtest/gtest.h>

#include <vector>

#include "ducta/Serialization/CdrWriter.hpp"

#include "TestMessages.hpp"

using namespace ducta;
using namespace ducta::Serialization;

namespace {

std::vector<uint8_t> bytes_of(Bytes const& buffer)
{
    return std::vector<uint8_t>(buffer.begin(), buffer.end());
}

/* The encapsulation header CDR_LE, then the payload */
std::vector<uint8_t> cdr(std::vector<uint8_t> payload)
{
    std::vector<uint8_t> result{0x00, 0x01, 0x00, 0x00};
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}

} // namespace

TEST(CdrWriterTest, starts_with_the_encapsulation_header)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    EXPECT_EQ(bytes_of(buffer), cdr({}));
    EXPECT_FALSE(writer.overflowed());
}

TEST(CdrWriterTest, primitives_are_little_endian_and_aligned_to_their_size)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    writer.write(uint8_t{1});
    writer.write(uint32_t{0x01020304}); // 3 bytes of padding
    writer.write(1.0);                  // offset 8: no padding
    writer.write(int16_t{-2});

    EXPECT_EQ(
        bytes_of(buffer),
        cdr({0x01, 0, 0, 0, 0x04, 0x03, 0x02, 0x01, 0, 0, 0, 0, 0, 0, 0xF0, 0x3F, 0xFE, 0xFF}));
}

TEST(CdrWriterTest, alignment_counts_from_the_end_of_the_header)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    writer.write(true);
    writer.write(int64_t{-1}); // aligned to 8 in the payload: 7 bytes of padding

    EXPECT_EQ(
        bytes_of(buffer),
        cdr({0x01, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}));
}

TEST(CdrWriterTest, float_bits)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    writer.write(-1.5f);
    EXPECT_EQ(bytes_of(buffer), cdr({0x00, 0x00, 0xC0, 0xBF}));
}

TEST(CdrWriterTest, strings_have_length_and_terminating_zero)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    writer.write(StringView{"ab"});
    writer.write(StringView{});
    writer.write("x");

    EXPECT_EQ(
        bytes_of(buffer),
        cdr({3, 0, 0, 0, 'a', 'b', 0, /* padding */ 0, 1, 0, 0, 0, 0, /* padding */ 0, 0, 0,
             2, 0, 0, 0, 'x', 0}));
}

TEST(CdrWriterTest, enumerations_as_their_size)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    writer.write(SerializationTest::Mode::Auto);
    EXPECT_EQ(bytes_of(buffer), cdr({0x02}));
}

TEST(CdrWriterTest, fixed_arrays_have_no_length)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    writer.write(Array<int16_t, 3>{1, 2, 3});
    EXPECT_EQ(bytes_of(buffer), cdr({1, 0, 2, 0, 3, 0}));
}

TEST(CdrWriterTest, sequences_have_a_count)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    int16_t const values[] = {7, 8};
    writer.write_sequence(Span<int16_t const>{values, 2});
    uint8_t const raw[] = {0xAA, 0xBB, 0xCC};
    writer.write_bytes(Span<uint8_t const>{raw, 3});

    EXPECT_EQ(bytes_of(buffer), cdr({2, 0, 0, 0, 7, 0, 8, 0, 3, 0, 0, 0, 0xAA, 0xBB, 0xCC}));
}

TEST(CdrWriterTest, time_is_seconds_and_nanoseconds)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    writer.write_time(Chrono::TimestampUS{1500000});
    writer.write_time(Chrono::TimestampUS{-1}); // 1 us before 1970: -1 s + 999999000 ns

    EXPECT_EQ(
        bytes_of(buffer),
        cdr({1, 0, 0, 0, 0x00, 0x65, 0xCD, 0x1D, 0xFF, 0xFF, 0xFF, 0xFF, 0x18, 0xC6, 0x9A, 0x3B}));
}

TEST(CdrWriterTest, types_with_a_serializer_nest)
{
    SerializationTest::Everything value;
    value.flag = true;
    value.value = 2.0;
    value.name = "ok";
    value.mode = SerializationTest::Mode::Lock;
    value.box = {1, 2, 3, 4};
    value.small = {-1, 0, 1};
    value.boxes = {{{5, 6, 7, 8}, {9, 10, 11, 12}}};

    Bytes buffer;
    CdrWriter writer{buffer};
    writer.write(value);

    EXPECT_EQ(
        bytes_of(buffer),
        cdr({
            1, 0, 0, 0, 0, 0, 0, 0,                         // flag, padding to 8
            0, 0, 0, 0, 0, 0, 0x00, 0x40,                   // value 2.0
            3, 0, 0, 0, 'o', 'k', 0,                        // name
            1,                                              // mode
            1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4, 0, 0, 0, // box
            0xFF, 0xFF, 0, 0, 1, 0,                         // small
            0, 0,                                           // padding to 4
            5, 0, 0, 0, 6, 0, 0, 0, 7, 0, 0, 0, 8, 0, 0, 0, // boxes[0]
            9, 0, 0, 0, 10, 0, 0, 0, 11, 0, 0, 0, 12, 0, 0, 0,
        }));
}

#if defined(DUCTA_USE_EMBEDDED_BACKEND)
TEST(CdrWriterTest, a_full_buffer_stops_the_writer)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    for (size_t i = 0; i < DUCTA_MAX_SERIALIZED_BYTES; ++i)
    {
        writer.write(uint8_t{1});
    }
    EXPECT_TRUE(writer.overflowed());
    EXPECT_EQ(buffer.size(), static_cast<size_t>(DUCTA_MAX_SERIALIZED_BYTES));

    writer.write(uint32_t{5}); // nothing more is written
    EXPECT_EQ(buffer.size(), static_cast<size_t>(DUCTA_MAX_SERIALIZED_BYTES));
}
#endif
