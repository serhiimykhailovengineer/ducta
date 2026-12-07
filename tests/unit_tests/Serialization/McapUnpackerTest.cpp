#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "ducta/IO/Connection.hpp"
#include "ducta/Serialization/McapPacker.hpp"
#include "ducta/Serialization/McapUnpacker.hpp"

using namespace ducta;
using namespace ducta::Serialization;

namespace {

using Packet = std::vector<uint8_t>;

struct Copy
{
    std::string topic;
    std::string schema_name;
    std::string schema_encoding;
    std::string schema;
    std::string encoding;
    uint32_t sequence;
    Chrono::TimestampUS timestamp;
    Packet data;
};

class McapUnpackerTest : public ::testing::Test
{
public:
    void receive(void* raw)
    {
        auto const& message = *static_cast<SerializedMessage const*>(raw);
        copies.push_back(Copy{
            std::string(message.topic.data(), message.topic.size()),
            std::string(message.schema_name.data(), message.schema_name.size()),
            std::string(message.schema_encoding.data(), message.schema_encoding.size()),
            std::string(message.schema.data(), message.schema.size()),
            std::string(message.encoding.data(), message.encoding.size()),
            message.sequence, message.timestamp, Packet(message.data.begin(), message.data.end())});
    }

protected:
    void SetUp() override
    {
        ASSERT_TRUE(packer.init());
        ASSERT_TRUE(unpacker.init());
        unpacker.message.subscribe(makeFunctionRef<McapUnpackerTest, &McapUnpackerTest::receive>(*this));
    }

    void encode(StringView schema = "int32 x\n")
    {
        uint8_t const data[] = {0, 1, 0, 0, 23, 0, 0, 0};
        packer.OnEvent(SerializedMessage{
            "/x", "test/msg/X", "ros2msg", schema, "cdr", 7, Chrono::TimestampUS{0}, {data, sizeof(data)}});
        packer.iterate(Chrono::TimestampUS{1234});
    }

    void input(Span<uint8_t const> bytes)
    {
        McapUnpacker::Received const items{&bytes, 1};
        unpacker.received.notify(items);
        unpacker.iterate();
    }

    void check_message(Copy const& value)
    {
        EXPECT_EQ(value.topic, "/x");
        EXPECT_EQ(value.schema_name, "test/msg/X");
        EXPECT_EQ(value.schema_encoding, "ros2msg");
        EXPECT_EQ(value.encoding, "cdr");
        EXPECT_EQ(value.sequence, 7u);
        EXPECT_EQ(value.timestamp, Chrono::TimestampUS{1234});
        EXPECT_EQ(value.data, (Packet{0, 1, 0, 0, 23, 0, 0, 0}));
    }

    McapPacker packer{{64, 0}};
    McapUnpacker unpacker;
    IO::Connection connection = packer.packets.bind(IO::InputRef{unpacker.received});
    std::vector<Copy> copies;
};

} // namespace

TEST_F(McapUnpackerTest, packet_list_round_trip)
{
    encode();
    unpacker.iterate();
    ASSERT_EQ(copies.size(), 1u);
    check_message(copies.front());
    EXPECT_EQ(copies.front().schema, "int32 x\n");
}

TEST_F(McapUnpackerTest, stream_record_parts_arrive_in_different_frames)
{
    encode();
    ASSERT_TRUE(unpacker.received.ready());
    auto const packets = unpacker.received.value();
    Packet bytes;
    for (auto packet : packets)
    {
        bytes.insert(bytes.end(), packet.begin(), packet.end());
    }

    for (size_t offset = 0; offset < bytes.size(); ++offset)
    {
        input(Span<uint8_t const>{bytes.data() + offset, 1});
    }
    ASSERT_EQ(copies.size(), 1u);
    check_message(copies.front());
}

TEST_F(McapUnpackerTest, a_message_needs_a_channel_and_its_schema)
{
    encode();
    ASSERT_TRUE(unpacker.received.ready());
    auto const packets = unpacker.received.value();
    ASSERT_EQ(packets.size(), 3u);

    input(packets[1]);
    input(packets[2]);
    EXPECT_TRUE(copies.empty());

    input(packets[0]);
    input(packets[2]);
    ASSERT_EQ(copies.size(), 1u);
    check_message(copies.front());
}

TEST_F(McapUnpackerTest, a_new_schema_record_replaces_the_old_schema)
{
    encode();
    unpacker.iterate();
    packer.release();
    ASSERT_TRUE(packer.init());
    encode("int32 value\n");
    unpacker.iterate();

    ASSERT_EQ(copies.size(), 2u);
    EXPECT_EQ(copies[0].schema, "int32 x\n");
    EXPECT_EQ(copies[1].schema, "int32 value\n");
    check_message(copies[1]);
}
