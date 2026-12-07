#include <gtest/gtest.h>

#include <fstream>
#include <vector>

#include "ducta/Configuration/Configuration.hpp"
#include "ducta/DuctaEngine.hpp"
#include "ducta/IO/InputRef.hpp"
#include "ducta/IO/TInput.hpp"
#include "ducta/Pipeline/DeclareNode.hpp"
#include "ducta/Serialization/McapPacker.hpp"

using namespace ducta;
using namespace ducta::Serialization;

DECLARE_NODE(McapPacker, ducta::Serialization::McapPacker);

namespace {

using Packet = std::vector<uint8_t>;
using Packets = std::vector<Packet>;

constexpr ChannelRegistration channel{"/x", "test/msg/X", "int32 x\n"};
constexpr uint8_t cdr[] = {0, 1, 0, 0, 23, 0, 0, 0};

struct Clock
{
    Chrono::TimestampUS epoch() { return Chrono::TimestampUS{0}; }
    Chrono::TimestampUS now() { return Chrono::TimestampUS{0}; }
    void sleepFor(Chrono::TimestampUS) {}
};

struct Stop
{
    bool stopRequested() const { return true; }
};

SerializedMessage message()
{
    return {channel.topic, channel.schema_name, "ros2msg", channel.schema, "cdr",
            7, Chrono::TimestampUS{0}, {cdr, sizeof(cdr)}};
}

class McapPackerTest : public ::testing::Test
{
protected:
    McapPacker packer{{64, 10}};
    IO::TInput<McapPacker::Packets const&> input;
    IO::Connection connection = packer.packets.bind(IO::InputRef{input});

    Packets take_packets(int64_t time_us)
    {
        packer.iterate(Chrono::TimestampUS{time_us});
        Packets result;
        if (input.ready())
        {
            for (auto packet : input.value())
            {
                EXPECT_LE(packet.size(), 64u);
                result.emplace_back(packet.begin(), packet.end());
            }
        }
        return result;
    }
};

} // namespace

TEST_F(McapPackerTest, records_match_the_wire_format)
{
    packer.OnEvent(channel);
    ASSERT_TRUE(packer.init());
    EXPECT_TRUE(take_packets(999).empty());
    auto value = message();
    uint8_t data[] = {0, 1, 0, 0, 23, 0, 0, 0};
    value.data = {data, sizeof(data)};
    packer.OnEvent(value);
    data[4] = 0;

    Packets const expected{
        {3, 39, 0, 0, 0, 0, 0, 0, 0, 1, 0,
         10, 0, 0, 0, 't', 'e', 's', 't', '/', 'm', 's', 'g', '/', 'X',
         7, 0, 0, 0, 'r', 'o', 's', '2', 'm', 's', 'g',
         8, 0, 0, 0, 'i', 'n', 't', '3', '2', ' ', 'x', '\n'},
        {4, 21, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 2, 0, 0, 0, '/', 'x',
         3, 0, 0, 0, 'c', 'd', 'r', 0, 0, 0, 0},
        {5, 30, 0, 0, 0, 0, 0, 0, 0, 1, 0, 7, 0, 0, 0,
         0x40, 0x42, 0x0f, 0, 0, 0, 0, 0, 0x40, 0x42, 0x0f, 0, 0, 0, 0, 0,
         0, 1, 0, 0, 23, 0, 0, 0}};
    auto const actual = take_packets(1000);
    ASSERT_EQ(actual, expected);

    std::ofstream golden{DUCTA_MCAP_GOLDEN_FILE, std::ios::binary};
    for (auto const& packet : actual)
    {
        golden.write(reinterpret_cast<char const*>(packet.data()), packet.size());
    }
    golden.close();
    ASSERT_TRUE(golden);
}

TEST_F(McapPackerTest, announcements_repeat_at_the_interval)
{
    packer.OnEvent(channel);
    ASSERT_TRUE(packer.init());
    packer.OnEvent(message());
    auto const first = take_packets(1000);
    ASSERT_EQ(first.size(), 3u);

    packer.OnEvent(message());
    auto const next = take_packets(10999);
    ASSERT_EQ(next.size(), 1u);
    EXPECT_EQ(next[0][0], 5);

    EXPECT_EQ(take_packets(11000), (Packets{first[0], first[1]}));
    EXPECT_TRUE(take_packets(11001).empty());
}

TEST_F(McapPackerTest, channels_with_the_same_schema_use_one_schema_id)
{
    packer.OnEvent(channel);
    packer.OnEvent(ChannelRegistration{"/y", channel.schema_name, channel.schema});
    ASSERT_TRUE(packer.init());
    auto second = message();
    second.topic = "/y";
    packer.OnEvent(message());
    packer.OnEvent(second);
    auto const packets = take_packets(1000);
    ASSERT_EQ(packets.size(), 4u);
    EXPECT_EQ(packets[0][0], 3);
    ASSERT_EQ(packets[1].size(), 60u);
    EXPECT_EQ(packets[1][0], 4);
    EXPECT_EQ(packets[1][30], 4);
    EXPECT_EQ(packets[1][39], 2);
    EXPECT_EQ(packets[1][41], 1);
    EXPECT_EQ(packets[3][9], 2);
}

TEST_F(McapPackerTest, a_large_message_does_not_stop_the_next_message)
{
    ASSERT_TRUE(packer.init());
    uint8_t large[34] = {};
    auto value = message();
    value.data = {large, sizeof(large)};
    packer.OnEvent(value);
    packer.OnEvent(message());
    auto const packets = take_packets(1000);
    ASSERT_EQ(packets.size(), 3u);
    EXPECT_EQ(packets[2].size(), 39u);
}

TEST_F(McapPackerTest, startup_fails_if_an_announcement_does_not_fit_in_a_packet)
{
    packer.OnEvent(ChannelRegistration{"/x", "test/msg/Large",
        "int32 first\nint32 second\nint32 third\nint32 fourth\n"});
    auto const status = packer.init();
    ASSERT_FALSE(status);
    EXPECT_EQ(status.error().message, "An MCAP announcement exceeds max_packet_bytes");
}

TEST(McapPackerStartup, serializer_registers_the_channel_before_the_first_frame)
{
    Clock clock;
    using Storage = Pipeline::StaticNodeStorage<sizeof(McapPacker) + 1024, 2>;
    DuctaEngine<Storage> engine{clock};
    Configuration::PropTree tree;
    Configuration::Diagnostics diagnostics;
    ASSERT_TRUE(Configuration::loadJson(R"({
        "nodes": {
            "serializer": { "type": "SerCdrRect", "config": { "topic": "/rect" } },
            "packer": { "type": "McapPacker", "config": { "max_packet_bytes": 64 } }
        },
        "pipeline": { "order": ["serializer", "packer"] }
    })", tree, diagnostics));
    ASSERT_TRUE(engine.configure(tree, diagnostics));
    EXPECT_EQ(engine.run(Stop{}), EXIT_FAILURE);
}

#if defined(DUCTA_USE_EMBEDDED_BACKEND)
TEST(McapPackerCapacity, startup_fails_if_the_announcements_do_not_fit_in_a_frame)
{
    McapPacker packer{{DUCTA_MCAP_FRAME_BYTES, 0}};
    std::string const schema(DUCTA_MCAP_FRAME_BYTES - 50, 'x');
    packer.OnEvent(ChannelRegistration{"/x", "test/msg/Large", {schema.data(), schema.size()}});
    auto const status = packer.init();
    ASSERT_FALSE(status);
    EXPECT_EQ(status.error().message, "The MCAP announcements exceed DUCTA_MCAP_FRAME_BYTES");
}
#endif
