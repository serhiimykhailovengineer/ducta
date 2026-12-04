#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "ducta/Configuration/Configuration.hpp"
#include "ducta/DuctaEngine.hpp"
#include "ducta/IO/DefineInputs.hpp"
#include "ducta/IO/DefineOutputs.hpp"
#include "ducta/IO/TInput.hpp"
#include "ducta/IO/TOutput.hpp"
#include "ducta/Network/UDPReceiver.hpp"
#include "ducta/Network/UDPSender.hpp"
#include "ducta/Pipeline/DeclareNode.hpp"

using namespace ducta;
using namespace ducta::Network;

namespace NetworkTest {

using Datagrams = std::vector<std::vector<uint8_t>>;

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

/* Frames 1 and 3 give bytes {0xCD, frame}, frame 2 gives nothing */
struct ByteSource
{
    IO::TOutput<Span<uint8_t const>> bytes;
    uint8_t frame = 0;
    uint8_t buffer[2] = {0xCD, 0};

    void init()
    {
        frame = 0;
    }
    void iterate()
    {
        ++frame;
        if (frame % 2 == 1)
        {
            buffer[1] = frame;
            bytes.set(Span<uint8_t const>{buffer, sizeof(buffer)});
        }
    }
    void release()
    {
    }
};

/* A copy of each new value, with the frame */
inline Datagrams sink_values;
inline std::vector<int> sink_frames;

struct ByteSink
{
    IO::TInput<Span<uint8_t const> const&> bytes;
    int frame = 0;

    void init()
    {
        frame = 0;
    }
    void iterate()
    {
        ++frame;
        if (bytes.ready())
        {
            Span<uint8_t const> const value = bytes.value();
            sink_values.emplace_back(value.begin(), value.end());
            sink_frames.push_back(frame);
        }
    }
    void release()
    {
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

} // namespace NetworkTest

DEFINE_NODE_OUTPUTS(NetworkTest::ByteSource, ("bytes", bytes));
DEFINE_NODE_INPUTS(NetworkTest::ByteSink, ("bytes", bytes));
DECLARE_NODE(NetSource, NetworkTest::ByteSource);
DECLARE_NODE(NetSink, NetworkTest::ByteSink);
DECLARE_NODE(NetUDPOut, ducta::Network::UDPSender);
DECLARE_NODE(NetUDPIn, ducta::Network::UDPReceiver);

namespace {

using namespace NetworkTest;

/* source -> sender */
std::string sender_json(std::string const& host, int port)
{
    return R"({
  "nodes": {
    "source": { "type": "NetSource" },
    "out": { "type": "NetUDPOut", "config": { "host": ")" + host + R"(", "port": )" + std::to_string(port) + R"( } }
  },
  "pipeline": {
    "order": ["source", "out"],
    "connections": [ { "source.bytes": "out.send" } ]
  }
})";
}

/* receiver -> sink */
std::string receiver_json(int local_port)
{
    return R"({
  "nodes": {
    "in": { "type": "NetUDPIn", "config": { "local_port": )" + std::to_string(local_port) + R"( } },
    "sink": { "type": "NetSink" }
  },
  "pipeline": {
    "order": ["in", "sink"],
    "connections": [ { "in.received": "sink.bytes" } ]
  }
})";
}

bool configure(DuctaEngine<>& engine, std::string const& json, std::vector<std::string>* messages = nullptr)
{
    Configuration::PropTree tree;
    Configuration::Diagnostics diagnostics;
    bool const ok = Configuration::loadJson(StringView{json.data(), json.size()}, tree, diagnostics) &&
                    engine.configure(tree, diagnostics);
    for (Configuration::Diagnostic const& diagnostic : diagnostics)
    {
        std::string const text(diagnostic.message.data(), diagnostic.message.size());
        if (messages != nullptr)
        {
            messages->push_back(text);
        }
        else
        {
            ADD_FAILURE() << text;
        }
    }
    return ok;
}

/* A loopback port that is free now */
uint16_t free_port()
{
    UDPSocket socket;
    EXPECT_TRUE(socket.bind(*Address::resolve("127.0.0.1", 0)));
    return socket.local_address()->port();
}

void bind_loopback(UDPSocket& socket)
{
    ASSERT_TRUE(socket.bind(*Address::resolve("127.0.0.1", 0)));
}

/* All datagrams that come to the socket */
Datagrams receive_all(UDPSocket& socket)
{
    Datagrams datagrams;
    for (;;)
    {
        std::vector<uint8_t> buffer(256);
        Address from;
        auto received =
            socket.receive_from(Span<uint8_t>{buffer.data(), buffer.size()}, from, Chrono::TimestampUS{200000});
        if (!received || !*received)
        {
            return datagrams;
        }
        buffer.resize(**received);
        datagrams.push_back(buffer);
    }
}

void send(UDPSocket& socket, std::vector<uint8_t> const& bytes, uint16_t port)
{
    ASSERT_TRUE(socket.send_to(Span<uint8_t const>{bytes.data(), bytes.size()}, *Address::resolve("127.0.0.1", port)));
}

} // namespace

TEST(UDPSenderTest, each_new_value_of_send_becomes_a_datagram)
{
    UDPSocket peer;
    bind_loopback(peer);

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, sender_json("127.0.0.1", peer.local_address()->port())));
    EXPECT_EQ(engine.run(StopAfter{3}), EXIT_SUCCESS);

    Datagrams const datagrams = receive_all(peer);
    ASSERT_EQ(datagrams.size(), 2u); // frame 2 has no new value
    EXPECT_EQ(datagrams[0], (std::vector<uint8_t>{0xCD, 1}));
    EXPECT_EQ(datagrams[1], (std::vector<uint8_t>{0xCD, 3}));
}

TEST(UDPReceiverTest, received_datagrams_come_one_in_each_frame)
{
    sink_values.clear();
    sink_frames.clear();
    uint16_t const port = free_port();

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, receiver_json(port)));

    /* The node binds in run() (init): the stop token sends when the first frame starts */
    UDPSocket peer;
    bind_loopback(peer);
    struct Sender
    {
        UDPSocket* peer;
        uint16_t port;
        mutable int frame = 0;
        bool stopRequested() const
        {
            ++frame;
            if (frame == 1)
            {
                send(*peer, {1, 2, 3}, port);
                send(*peer, {4}, port);
                send(*peer, {}, port);
            }
            return frame > 5;
        }
    };

    EXPECT_EQ(engine.run(Sender{&peer, port}), EXIT_SUCCESS);

    ASSERT_EQ(sink_values.size(), 3u);
    EXPECT_EQ(sink_values[0], (std::vector<uint8_t>{1, 2, 3}));
    EXPECT_EQ(sink_values[1], (std::vector<uint8_t>{4}));
    EXPECT_TRUE(sink_values[2].empty());
    EXPECT_LT(sink_frames[0], sink_frames[1]);
    EXPECT_LT(sink_frames[1], sink_frames[2]);
}

TEST(UDPSenderTest, without_a_peer_the_pipeline_continues)
{
    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, sender_json("127.0.0.1", free_port())));
    EXPECT_EQ(engine.run(StopAfter{3}), EXIT_SUCCESS);
}

TEST(UDPSenderTest, config_rules)
{
    FakeClock clock;
    DuctaEngine<> engine{clock};

    std::vector<std::string> messages;
    EXPECT_FALSE(configure(engine, sender_json("", 14555), &messages));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_NE(messages[0].find("must not be empty"), std::string::npos);

    messages.clear();
    EXPECT_FALSE(configure(engine, sender_json("127.0.0.1", 0), &messages));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_NE(messages[0].find("must not be 0"), std::string::npos);
}

TEST(UDPReceiverTest, config_rules)
{
    FakeClock clock;
    DuctaEngine<> engine{clock};

    std::vector<std::string> messages;
    EXPECT_FALSE(configure(engine, receiver_json(0), &messages));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_NE(messages[0].find("must not be 0"), std::string::npos);
}
