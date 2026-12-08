#include <gtest/gtest.h>

#include <type_traits>

#include "ducta/Stream/Reader.hpp"
#include "ducta/Stream/Writer.hpp"

using namespace ducta;
using namespace ducta::Stream;

namespace {

struct Source
{
    uint8_t default_bytes[7] = {'a', 'b', '\n', '\n', 'c', 'd', '\n'};
    Span<uint8_t const> bytes{default_bytes};
    size_t ready = bytes.size();
    size_t position = 0;

    Span<uint8_t const> peek() const
    {
        return bytes.subspan(position, ready - position);
    }

    void consume(size_t count)
    {
        position += count;
    }

};

struct BadSignatures
{
    int read() const;
    int write(Span<uint8_t const>);
    Span<uint8_t const> peek();
};

static_assert(std::is_constructible_v<Reader, Source&>);
static_assert(!std::is_constructible_v<Reader, BadSignatures&>);
static_assert(!std::is_constructible_v<Writer, BadSignatures&>);

} // namespace

TEST(StreamReaderTest, read_is_limited_by_the_output_and_available_bytes)
{
    Source source;
    source.ready = 3;
    Reader reader{source};
    uint8_t output[2] = {};
    auto const first = reader.read(output);
    ASSERT_TRUE(first);
    EXPECT_EQ(*first, 2u);
    EXPECT_EQ(output[0], 'a');
    EXPECT_EQ(output[1], 'b');

    auto const second = reader.read(output);
    ASSERT_TRUE(second);
    EXPECT_EQ(*second, 1u);
    EXPECT_EQ(output[0], '\n');

    auto const empty = reader.read(output);
    ASSERT_TRUE(empty);
    EXPECT_EQ(*empty, 0u);
}

TEST(StreamReaderTest, read_until_consumes_the_delimiter)
{
    Source source;
    Reader reader{source};
    uint8_t output[2] = {};
    auto const line = reader.read_until(output, '\n');
    ASSERT_TRUE(line);
    EXPECT_TRUE(line->delimiter_found);
    EXPECT_EQ(line->bytes_read, 2u);
    EXPECT_EQ(output[0], 'a');
    EXPECT_EQ(output[1], 'b');

    auto const empty_line = reader.read_until(output, '\n');
    ASSERT_TRUE(empty_line);
    EXPECT_TRUE(empty_line->delimiter_found);
    EXPECT_EQ(empty_line->bytes_read, 0u);
    EXPECT_EQ(source.position, 4u);
}

TEST(StreamReaderTest, read_until_can_continue_when_more_bytes_arrive)
{
    Source source;
    source.ready = 1;
    Reader reader{source};
    uint8_t output[3] = {};
    auto const first = reader.read_until(output, '\n');
    ASSERT_TRUE(first);
    EXPECT_FALSE(first->delimiter_found);
    ASSERT_EQ(first->bytes_read, 1u);

    source.ready = 3;
    auto const second = reader.read_until(Span<uint8_t>{output}.subspan(first->bytes_read), '\n');
    ASSERT_TRUE(second);
    EXPECT_TRUE(second->delimiter_found);
    EXPECT_EQ(second->bytes_read, 1u);
    EXPECT_EQ(output[0], 'a');
    EXPECT_EQ(output[1], 'b');
}

TEST(StreamReaderTest, byte_read_reports_an_error_for_a_packet_reader)
{
    struct PacketSource
    {
        Reader::Packets read() const { return {}; }
    } source;
    Reader reader{source};
    uint8_t output[1] = {};
    EXPECT_FALSE(reader.read(output));
    EXPECT_FALSE(reader.read_until(output, '\n'));
}

TEST(StreamReaderTest, http_header_line_ends_with_crlf_across_reads)
{
    char const headers[] = "Host: localhost\r\n\r\n";
    auto const header = StringView{"Host: localhost"};
    Source source;
    source.bytes = {reinterpret_cast<uint8_t const*>(headers), sizeof(headers) - 1};
    source.ready = header.size() + 1;
    Reader reader{source};
    uint8_t output[15] = {};

    auto const first = reader.read_until(output, "\r\n");
    ASSERT_TRUE(first);
    EXPECT_FALSE(first->delimiter_found);
    EXPECT_EQ(first->bytes_read, header.size());
    EXPECT_EQ(source.position, header.size());
    EXPECT_EQ((StringView{reinterpret_cast<char const*>(output), sizeof(output)}), header);

    source.ready = source.bytes.size();
    auto const end = reader.read_until(Span<uint8_t>{}, "\r\n");
    ASSERT_TRUE(end);
    EXPECT_TRUE(end->delimiter_found);
    EXPECT_EQ(end->bytes_read, 0u);
    EXPECT_EQ(source.position, header.size() + 2);

    auto const blank = reader.read_until(output, "\r\n");
    ASSERT_TRUE(blank);
    EXPECT_TRUE(blank->delimiter_found);
    EXPECT_EQ(blank->bytes_read, 0u);
    EXPECT_EQ(source.position, source.bytes.size());
}

TEST(StreamReaderTest, a_delimiter_prefix_is_data_if_the_next_byte_differs)
{
    uint8_t const bytes[] = {'\r', 'x', '\r', '\n'};
    Source source;
    source.bytes = {bytes, sizeof(bytes)};
    source.ready = 1;
    Reader reader{source};
    uint8_t output[2] = {};
    auto const first = reader.read_until(output, "\r\n");
    ASSERT_TRUE(first);
    EXPECT_FALSE(first->delimiter_found);
    EXPECT_EQ(source.position, 0u);
    source.ready = sizeof(bytes);
    auto const second = reader.read_until(output, "\r\n");
    ASSERT_TRUE(second);
    EXPECT_TRUE(second->delimiter_found);
    EXPECT_EQ(second->bytes_read, 2u);
    EXPECT_EQ(output[0], '\r');
    EXPECT_EQ(output[1], 'x');
}
