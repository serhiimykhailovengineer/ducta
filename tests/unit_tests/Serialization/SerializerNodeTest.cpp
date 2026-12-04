#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "ducta/Configuration/Configuration.hpp"
#include "ducta/DuctaEngine.hpp"
#include "ducta/IO/DeclareEvent.hpp"
#include "ducta/IO/DefineOutputs.hpp"
#include "ducta/IO/TOutput.hpp"
#include "ducta/Serialization/SerializerNode.hpp"

#include "TestMessages.hpp"

using namespace ducta;
using namespace ducta::Serialization;

namespace SerializationTest {

/* Frame start times 1000, 2000, ... */
struct FakeClock
{
    Chrono::TimestampUS time{0};

    Chrono::TimestampUS epoch()
    {
        return Chrono::TimestampUS{0};
    }
    Chrono::TimestampUS now()
    {
        time += Chrono::TimestampUS{1000};
        return time;
    }
    void sleepFor(Chrono::TimestampUS)
    {
    }
};

/* Produces Channels with aileron = 0.5 * frame, Rect only on odd frames */
struct Source
{
    IO::TOutput<Channels> channels;
    IO::TOutput<Rect> rect;
    int frame = 0;

    void init()
    {
        frame = 0;
    }
    void iterate()
    {
        ++frame;
        Channels value;
        value.aileron = 0.5f * static_cast<float>(frame);
        channels.set(value);
        if (frame % 2 == 1)
        {
            rect.set(Rect{frame, 0, 0, 0});
        }
    }
    void release()
    {
    }
};

/* A copy of every message (the event refers to the data of the emitter) */
struct Copy
{
    std::string topic;
    std::string schema_name;
    std::string schema_encoding;
    std::string schema;
    std::string encoding;
    uint32_t sequence;
    Chrono::TimestampUS timestamp;
    std::vector<uint8_t> data;
};

inline std::vector<Copy> received;

struct Receiver
{
    using SupportedEvents = EventList<SerializedMessage>;

    void init()
    {
    }
    void release()
    {
    }
    void OnEvent(SerializedMessage const& message)
    {
        received.push_back(Copy{
            std::string(message.topic.data(), message.topic.size()),
            std::string(message.schema_name.data(), message.schema_name.size()),
            std::string(message.schema_encoding.data(), message.schema_encoding.size()),
            std::string(message.schema.data(), message.schema.size()),
            std::string(message.encoding.data(), message.encoding.size()),
            message.sequence,
            message.timestamp,
            std::vector<uint8_t>(message.data.begin(), message.data.end())});
    }
};

struct StopAfter
{
    int frames;
    mutable int count = 0;
    bool stopRequested() const
    {
        return count++ >= frames;
    }
};

} // namespace SerializationTest

DEFINE_NODE_OUTPUTS(SerializationTest::Source, ("channels", channels), ("rect", rect));
DECLARE_NODE(SerSource, SerializationTest::Source);
DECLARE_NODE(SerReceiver, SerializationTest::Receiver);
DUCTA_DECLARE_SERIALIZER_NODE(SerCdrChannels, SerializationTest::Channels);
DUCTA_DECLARE_SERIALIZER_NODE(SerCdrRect, SerializationTest::Rect);

namespace {

using namespace SerializationTest;

char const* const kConfig = R"({
  "nodes": {
    "source": { "type": "SerSource" },
    "cdr_channels": { "type": "SerCdrChannels", "config": { "topic": "channels" } },
    "cdr_rect": { "type": "SerCdrRect", "config": { "topic": "target" } },
    "receiver": { "type": "SerReceiver" }
  },
  "pipeline": {
    "order": ["source", "cdr_channels", "cdr_rect", "receiver"],
    "connections": [
      { "source.channels": "cdr_channels.value" },
      { "source.rect": "cdr_rect.value" }
    ]
  }
})";

bool configure(DuctaEngine<>& engine, char const* json)
{
    Configuration::PropTree tree;
    Configuration::Diagnostics diagnostics;
    bool const ok = Configuration::loadJson(json, tree, diagnostics) && engine.configure(tree, diagnostics);
    for (Configuration::Diagnostic const& diagnostic : diagnostics)
    {
        ADD_FAILURE() << std::string(diagnostic.message.data(), diagnostic.message.size());
    }
    return ok;
}

std::vector<uint8_t> channels_cdr(float aileron)
{
    Bytes buffer;
    CdrWriter writer{buffer};
    Channels value;
    value.aileron = aileron;
    writer.write(value);
    return std::vector<uint8_t>(buffer.begin(), buffer.end());
}

} // namespace

TEST(SerializerNodeTest, every_new_value_becomes_a_message)
{
    received.clear();
    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, kConfig));
    EXPECT_EQ(engine.run(StopAfter{3}), EXIT_SUCCESS);

    // Frame 1: channels and rect, frame 2: channels, frame 3: channels and rect
    ASSERT_EQ(received.size(), 5u);

    Copy const& first = received[0];
    EXPECT_EQ(first.topic, "channels");
    EXPECT_EQ(first.schema_name, "test/msg/Channels");
    EXPECT_EQ(first.schema_encoding, "ros2msg");
    EXPECT_EQ(first.schema, std::string(Serializer<Channels>::schema().data(), Serializer<Channels>::schema().size()));
    EXPECT_EQ(first.encoding, "cdr");
    EXPECT_EQ(first.sequence, 0u);
    EXPECT_EQ(first.data, channels_cdr(0.5f));

    EXPECT_EQ(received[1].topic, "target");
    EXPECT_EQ(received[1].sequence, 0u);

    EXPECT_EQ(received[2].topic, "channels");
    EXPECT_EQ(received[2].sequence, 1u);
    EXPECT_EQ(received[2].data, channels_cdr(1.0f));

    EXPECT_EQ(received[4].topic, "target");
    EXPECT_EQ(received[4].sequence, 1u); // a sequence per topic
}

TEST(SerializerNodeTest, messages_have_the_start_time_of_their_frame)
{
    received.clear();
    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, kConfig));
    engine.run(StopAfter{2});

    ASSERT_EQ(received.size(), 3u);
    EXPECT_EQ(received[0].timestamp, received[1].timestamp); // the same frame, the same time
    EXPECT_GT(received[2].timestamp, received[0].timestamp);
}

TEST(SerializerNodeTest, sequence_restarts_with_a_new_run)
{
    received.clear();
    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, kConfig));
    engine.run(StopAfter{1});
    received.clear();
    engine.run(StopAfter{1});

    ASSERT_FALSE(received.empty());
    EXPECT_EQ(received[0].sequence, 0u);
}

TEST(SerializerNodeTest, topic_must_not_be_empty)
{
    FakeClock clock;
    DuctaEngine<> engine{clock};
    Configuration::PropTree tree;
    Configuration::Diagnostics diagnostics;
    ASSERT_TRUE(Configuration::loadJson(R"({
      "nodes": { "cdr": { "type": "SerCdrRect", "config": { "topic": "" } } },
      "pipeline": { "order": ["cdr"] }
    })", tree, diagnostics));
    EXPECT_FALSE(engine.configure(tree, diagnostics));
    EXPECT_EQ(diagnostics.error_count(), 1u);
}
