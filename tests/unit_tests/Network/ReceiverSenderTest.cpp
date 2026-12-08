#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "ducta/Configuration/Configuration.hpp"
#include "ducta/DuctaEngine.hpp"
#include "ducta/IO/DefineInputs.hpp"
#include "ducta/IO/DefineOutputs.hpp"
#include "ducta/IO/TInput.hpp"
#include "ducta/IO/TOutput.hpp"
#include "ducta/Network/Receiver.hpp"
#include "ducta/Network/Sender.hpp"
#include "ducta/Stream/ReaderNode.hpp"
#include "ducta/Network/UDPNode.hpp"
#include "ducta/Stream/WriterNode.hpp"
#include "ducta/Pipeline/DeclareNode.hpp"

using namespace ducta;
using namespace ducta::Network;

namespace NetTest {

using Bytes = std::vector<uint8_t>;
using StreamContracts = Pipeline::ContractList<Stream::Reader, Stream::Writer>;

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

/* In frames 1..count: bytes {0xCD, frame} */
inline int source_count = 0;

struct ByteSource
{
    IO::TOutput<Sender::Packets> single;
    IO::TOutput<Receiver::Received> packets;
    int frame = 0; // wider than the payload byte: it does not wrap
    uint8_t buffer[2] = {0xCD, 0};
    Span<uint8_t const> items[3] = {{buffer, 2}, {buffer, 1}, {buffer + 1, 1}};

    void init()
    {
        frame = 0;
    }
    void iterate()
    {
        ++frame;
        if (frame <= source_count)
        {
            buffer[1] = static_cast<uint8_t>(frame);
            single.set(Sender::Packets{items, 1});
            packets.set(Sender::Packets{items, 3});
        }
    }
    void release()
    {
    }
};

/* Each new list: its items and the frame */
struct Received
{
    int frame;
    std::vector<Bytes> items;
};
inline std::vector<Received> sink_lists;

struct ListSink
{
    IO::TInput<Receiver::Received const&> items;
    int frame = 0;

    void init()
    {
        frame = 0;
    }
    void iterate()
    {
        ++frame;
        if (items.ready())
        {
            Received list{frame, {}};
            for (Span<uint8_t const> const& item : items.value())
            {
                list.items.emplace_back(item.begin(), item.end());
            }
            sink_lists.push_back(list);
        }
    }
    void release()
    {
    }
};

/* Runs a step in each frame, with a short pause so that the system can move the bytes */
struct Driver
{
    std::function<bool(int)> step;
    int max_frames = 3000;
    mutable int frame = 0;

    bool stopRequested() const
    {
        ++frame;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return step(frame) || frame > max_frames;
    }
};

} // namespace NetTest

DEFINE_NODE_OUTPUTS(NetTest::ByteSource, ("single", single), ("packets", packets));
DEFINE_NODE_INPUTS(NetTest::ListSink, ("items", items));
DECLARE_NODE(NetSource, NetTest::ByteSource);
DECLARE_NODE(NetSink, NetTest::ListSink);
DECLARE_NODE(NetReceiver, ducta::Network::Receiver);
DECLARE_NODE(NetSender, ducta::Network::Sender);
DECLARE_NODE(ReaderNode, ducta::Stream::ReaderNode);
DECLARE_NODE(WriterNode, ducta::Stream::WriterNode);

namespace {

using namespace NetTest;

/* in (Receiver) -> sink; source -> out (Sender); in.link -> out.link (if shared) */
std::string pipeline(std::string const& receiver, std::string const& sender, bool shared = true,
                     bool send_packets = false)
{
    std::string nodes = R"("source": { "type": "NetSource" }, "sink": { "type": "NetSink" })";
    std::string order = R"("source")";
    std::string connections = send_packets ? R"({ "source.packets": "out.send" })" :
                                            R"({ "source.single": "out.send" })";
    if (!receiver.empty())
    {
        nodes += R"(, "in": { "type": "NetReceiver", "config": )" + receiver + " }";
        order = R"("in", )" + order;
        connections += R"(, { "in.received": "sink.items" })";
        if (shared)
        {
            connections += R"(, { "in.link": "out.link" })";
        }
    }
    nodes += R"(, "out": { "type": "NetSender", "config": )" + sender + " }";
    order += R"(, "sink", "out")";
    return R"({ "nodes": { )" + nodes + R"( }, "pipeline": { "order": [)" + order + R"(], "connections": [ )" +
           connections + " ] } }";
}

std::string config(std::string const& protocol, std::string const& host, int port, int local_port)
{
    std::string text = R"({ "protocol": ")" + protocol + R"(", "retry_frames": 1)";
    if (!host.empty())
    {
        text += R"(, "host": ")" + host + R"(", "port": )" + std::to_string(port);
    }
    if (local_port != 0)
    {
        text += R"(, "local_port": )" + std::to_string(local_port);
    }
    return text + " }";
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
            ADD_FAILURE() << text << "\n" << json;
        }
    }
    return ok;
}

Address loopback(uint16_t port)
{
    return *Address::resolve("127.0.0.1", port);
}

uint16_t free_udp_port()
{
    UDPSocket socket;
    EXPECT_TRUE(socket.bind(loopback(0)));
    return socket.local_address()->port();
}

uint16_t free_tcp_port()
{
    TCPSocket socket;
    EXPECT_TRUE(socket.listen(loopback(0)));
    return socket.local_address()->port();
}

void send_datagram(UDPSocket& socket, Bytes const& bytes, Address const& to)
{
    EXPECT_TRUE(socket.send_to(Span<uint8_t const>{bytes.data(), bytes.size()}, to));
}

/* One datagram, if one waits; from gets its sender */
bool read_datagram(UDPSocket& socket, Bytes& bytes, Address& from)
{
    uint8_t buffer[256];
    auto received = socket.receive_from(Span<uint8_t>{buffer, sizeof(buffer)}, from, Chrono::TimestampUS{0});
    if (!received || !*received)
    {
        return false;
    }
    bytes.assign(buffer, buffer + **received);
    return true;
}

void read_stream(TCPSocket& socket, Bytes& bytes)
{
    uint8_t buffer[256];
    auto received = socket.receive(Span<uint8_t>{buffer, sizeof(buffer)}, Chrono::TimestampUS{0});
    if (received && *received)
    {
        bytes.insert(bytes.end(), buffer, buffer + **received);
    }
}

void write_stream(TCPSocket& socket, Bytes const& bytes)
{
    EXPECT_TRUE(socket.send(Span<uint8_t const>{bytes.data(), bytes.size()}));
}

/* All bytes of all items */
Bytes joined()
{
    Bytes all;
    for (Received const& list : sink_lists)
    {
        for (Bytes const& item : list.items)
        {
            all.insert(all.end(), item.begin(), item.end());
        }
    }
    return all;
}

class NetworkNodes : public ::testing::Test
{
protected:
    void SetUp() override
    {
        sink_lists.clear();
        source_count = 0;
    }
};

} // namespace

// ---------- UDP ----------

TEST_F(NetworkNodes, sender_sends_each_packet_in_a_separate_datagram)
{
    UDPSocket peer;
    ASSERT_TRUE(peer.bind(loopback(0)));
    source_count = 1;

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline("", config("udp", "127.0.0.1", peer.local_address()->port(), 0),
                                           false, true)));
    std::vector<Bytes> datagrams;
    Driver driver{[&](int) {
        Bytes bytes;
        Address from;
        if (read_datagram(peer, bytes, from))
        {
            datagrams.push_back(bytes);
        }
        return datagrams.size() == 3;
    }, 100};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    EXPECT_EQ(datagrams, (std::vector<Bytes>{{0xCD, 1}, {0xCD}, {1}}));
}

TEST_F(NetworkNodes, udp_datagrams_of_one_frame_come_as_one_list)
{
    UDPSocket peer;
    ASSERT_TRUE(peer.bind(loopback(0)));
    uint16_t const port = free_udp_port();
    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(config("udp", "", 0, port), "{}")));

    Driver driver{[&](int frame) {
        if (frame == 1)
        {
            send_datagram(peer, {1, 2, 3}, loopback(port));
            send_datagram(peer, {4}, loopback(port));
            send_datagram(peer, {}, loopback(port));
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return frame > 4;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);

    ASSERT_EQ(sink_lists.size(), 1u);
    ASSERT_EQ(sink_lists[0].items.size(), 3u);
    EXPECT_EQ(sink_lists[0].items[0], (Bytes{1, 2, 3}));
    EXPECT_EQ(sink_lists[0].items[1], (Bytes{4}));
    EXPECT_TRUE(sink_lists[0].items[2].empty());
}

TEST_F(NetworkNodes, udp_more_datagrams_than_the_list_takes_come_in_the_next_frames)
{
    UDPSocket peer;
    ASSERT_TRUE(peer.bind(loopback(0)));
    uint16_t const port = free_udp_port();
    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(config("udp", "", 0, port), "{}")));

    size_t const count = DUCTA_MAX_RECEIVED_PER_FRAME * 2 + 1;
    Driver driver{[&](int frame) {
        if (frame == 1)
        {
            for (size_t i = 0; i < count; ++i)
            {
                send_datagram(peer, {static_cast<uint8_t>(i)}, loopback(port));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return frame > 100;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);

    Bytes expected;
    for (size_t i = 0; i < count; ++i)
    {
        expected.push_back(static_cast<uint8_t>(i));
    }
    EXPECT_EQ(joined(), expected);
    ASSERT_GE(sink_lists.size(), 3u);
    for (Received const& list : sink_lists)
    {
        EXPECT_LE(list.items.size(), static_cast<size_t>(DUCTA_MAX_RECEIVED_PER_FRAME));
    }
}

TEST_F(NetworkNodes, udp_sender_with_own_socket)
{
    UDPSocket peer;
    ASSERT_TRUE(peer.bind(loopback(0)));
    source_count = 3;

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline("", config("udp", "127.0.0.1", peer.local_address()->port(), 0))));
    EXPECT_EQ(engine.run(Driver{[](int frame) { return frame > 3; }}), EXIT_SUCCESS);

    std::vector<Bytes> datagrams;
    Bytes bytes;
    Address from;
    while (read_datagram(peer, bytes, from))
    {
        datagrams.push_back(bytes);
    }
    ASSERT_EQ(datagrams.size(), 3u);
    EXPECT_EQ(datagrams[2], (Bytes{0xCD, 3}));
}

TEST_F(NetworkNodes, udp_link_sends_from_the_port_of_the_receiver)
{
    /* The receiver sends first (host set, local port selected by the system); the peer answers to
     * the address that it sees, and the answer comes to the receiver */
    UDPSocket peer;
    ASSERT_TRUE(peer.bind(loopback(0)));
    source_count = 1;

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(config("udp", "127.0.0.1", peer.local_address()->port(), 0), "{}")));

    bool answered = false;
    Driver driver{[&](int) {
        Bytes bytes;
        Address from;
        if (!answered && read_datagram(peer, bytes, from))
        {
            EXPECT_EQ(bytes, (Bytes{0xCD, 1}));
            send_datagram(peer, {0xAA}, from);
            answered = true;
        }
        return !sink_lists.empty();
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);

    ASSERT_TRUE(answered);
    ASSERT_EQ(sink_lists.size(), 1u);
    EXPECT_EQ(sink_lists[0].items, (std::vector<Bytes>{{0xAA}}));
}

TEST_F(NetworkNodes, udp_link_without_host_answers_to_the_last_sender)
{
    UDPSocket peer;
    ASSERT_TRUE(peer.bind(loopback(0)));
    uint16_t const port = free_udp_port();
    source_count = 1000;

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(config("udp", "", 0, port), "{}")));

    Bytes answer;
    Driver driver{[&](int frame) {
        if (frame == 5)
        {
            send_datagram(peer, {0x11}, loopback(port));
        }
        Address from;
        Bytes bytes;
        if (read_datagram(peer, bytes, from))
        {
            answer = bytes;
            EXPECT_EQ(from.port(), port);
            return true;
        }
        return false;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);

    /* Before the first datagram there is no destination: the bytes are dropped */
    ASSERT_EQ(answer.size(), 2u);
    EXPECT_GE(answer[1], 5);
}

// ---------- TCP ----------

TEST_F(NetworkNodes, tcp_client_receiver_and_sender_use_one_connection)
{
    TCPSocket server;
    ASSERT_TRUE(server.listen(loopback(0)));
    uint16_t const port = server.local_address()->port();
    source_count = 3;

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(config("tcp", "127.0.0.1", port, 0), "{}")));

    TCPSocket client;
    TCPSocket second;
    bool second_came = false;
    Bytes from_sender;
    bool answered = false;
    Driver driver{[&](int) {
        if (!client.is_open())
        {
            (void)server.accept(client);
        }
        else
        {
            auto more = server.accept(second);
            second_came = second_came || (more && *more);
            read_stream(client, from_sender);
            /* The first value can be dropped while the connection is in progress */
            if (from_sender.size() >= 2 && !answered)
            {
                write_stream(client, {0x55, 0x66});
                answered = true;
            }
        }
        return answered && joined().size() >= 2;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);

    /* The source gives bytes in frames 1..3; the first may come before the connection */
    EXPECT_FALSE(second_came);
    EXPECT_GE(from_sender.size(), 2u);
    EXPECT_EQ(joined(), (Bytes{0x55, 0x66}));
}

TEST_F(NetworkNodes, tcp_server_receiver_and_sender_use_one_connection)
{
    uint16_t const port = free_tcp_port();
    source_count = 1000;

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(config("tcp", "", 0, port), "{}")));

    TCPSocket client;
    bool connecting = false;
    Bytes from_sender;
    Driver driver{[&](int frame) {
        if (frame == 2)
        {
            auto started = client.connect(loopback(port));
            EXPECT_TRUE(started);
            connecting = started && !*started;
        }
        if (frame > 2 && connecting)
        {
            auto done = client.finish_connect();
            connecting = done && !*done;
        }
        if (frame == 20)
        {
            write_stream(client, {1, 2, 3});
        }
        if (frame > 2 && !connecting)
        {
            read_stream(client, from_sender);
        }
        return joined().size() >= 3 && from_sender.size() >= 4;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);

    EXPECT_EQ(joined(), (Bytes{1, 2, 3}));
    ASSERT_GE(from_sender.size(), 4u);
    EXPECT_EQ(from_sender[0], 0xCD);
}

TEST_F(NetworkNodes, tcp_sender_with_own_socket_connects_again)
{
    TCPSocket server;
    ASSERT_TRUE(server.listen(loopback(0)));
    uint16_t const port = server.local_address()->port();
    source_count = 100000;

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline("", config("tcp", "127.0.0.1", port, 0))));

    TCPSocket client;
    int connections = 0;
    Bytes bytes;
    Driver driver{[&](int) {
        if (!client.is_open())
        {
            auto accepted = server.accept(client);
            if (accepted && *accepted)
            {
                ++connections;
                bytes.clear();
            }
            return false;
        }
        read_stream(client, bytes);
        if (connections == 1 && bytes.size() >= 4)
        {
            client.close(); // the server closes; the sender must connect again
        }
        return connections == 2 && bytes.size() >= 4;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    EXPECT_EQ(connections, 2);
}

TEST_F(NetworkNodes, tcp_sender_with_own_socket_listens)
{
    uint16_t const port = free_tcp_port();
    source_count = 100000;

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline("", config("tcp", "", 0, port))));

    TCPSocket client;
    bool connecting = false;
    Bytes bytes;
    Driver driver{[&](int frame) {
        if (frame == 2)
        {
            auto started = client.connect(loopback(port));
            connecting = started && !*started;
        }
        if (frame > 2 && connecting)
        {
            auto done = client.finish_connect();
            connecting = done && !*done;
        }
        if (frame > 2 && !connecting)
        {
            write_stream(client, {9, 9}); // the sender reads and drops it
            read_stream(client, bytes);
        }
        return bytes.size() >= 4;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    ASSERT_GE(bytes.size(), 4u);
    EXPECT_EQ(bytes[0], 0xCD);
}

// ---------- Common ----------

TEST_F(NetworkNodes, sender_without_link_and_protocol_drops_and_continues)
{
    source_count = 3;
    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline("", "{}")));
    EXPECT_EQ(engine.run(Driver{[](int frame) { return frame > 3; }}), EXIT_SUCCESS);
}

TEST_F(NetworkNodes, receiver_on_a_used_port_fails_in_init)
{
    TCPSocket used;
    ASSERT_TRUE(used.listen(Address::any(0)));
    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(config("tcp", "", 0, used.local_address()->port()), "{}")));
    EXPECT_NE(engine.run(Driver{[](int frame) { return frame > 3; }}), EXIT_SUCCESS);
}

TEST_F(NetworkNodes, receiver_config_rules)
{
    struct Case
    {
        std::string config;
        std::string message;
    };
    std::vector<Case> const cases{
        {R"({ "protocol": "x", "local_port": 1 })", "must be udp, tcp or ws"},
        {R"({ "protocol": "udp" })", "udp: set local_port"},
        {R"({ "protocol": "udp", "host": "127.0.0.1" })", "must not be 0 when host is set"},
        {R"({ "protocol": "tcp" })", "tcp, ws: set host and port to connect"},
        {R"({ "protocol": "tcp", "host": "127.0.0.1", "port": 1, "local_port": 2 })", "not both"},
    };
    for (Case const& c : cases)
    {
        FakeClock clock;
        DuctaEngine<> engine{clock};
        std::vector<std::string> messages;
        EXPECT_FALSE(configure(engine, pipeline(c.config, "{}"), &messages)) << c.config;
        ASSERT_EQ(messages.size(), 1u) << c.config;
        EXPECT_NE(messages[0].find(c.message), std::string::npos) << messages[0];
    }
}

TEST_F(NetworkNodes, sender_config_rules)
{
    struct Case
    {
        std::string config;
        std::string message;
    };
    std::vector<Case> const cases{
        {R"({ "protocol": "x" })", "must be empty"},
        {R"({ "host": "127.0.0.1", "port": 1 })", "need a protocol"},
        {R"({ "protocol": "udp" })", "udp: must not be empty"},
        {R"({ "protocol": "tcp" })", "tcp, ws: set host and port to connect"},
    };
    for (Case const& c : cases)
    {
        FakeClock clock;
        DuctaEngine<> engine{clock};
        std::vector<std::string> messages;
        EXPECT_FALSE(configure(engine, pipeline("", c.config), &messages)) << c.config;
        ASSERT_EQ(messages.size(), 1u) << c.config;
        EXPECT_NE(messages[0].find(c.message), std::string::npos) << messages[0];
    }
}

TEST_F(NetworkNodes, reader_and_writer_use_the_same_udp_node)
{
    UDPSocket peer;
    ASSERT_TRUE(peer.bind(loopback(0)));
    auto const port = free_udp_port();
    FakeClock clock;
    Pipeline::NodeFactory factory{Pipeline::NodeFactory::instance()};
    factory.register_type<UDPNode>("UDPNode", StreamContracts{});
    DuctaEngine<> engine{clock, factory};
    std::string const json = R"({
        "nodes": {
            "rx": {"type": "ReaderNode", "dependencies": ["udp"], "config": {}},
            "tx": {"type": "WriterNode", "dependencies": ["udp"], "config": {}},
            "udp": {"type": "UDPNode", "config": {"local_port": )" + std::to_string(port) + R"(}},
            "sink": {"type": "NetSink"},
            "source": {"type": "NetSource"}
        },
        "pipeline": {
            "order": ["udp", "rx", "source", "sink", "tx"],
            "connections": [{"rx.data": "sink.items"}, {"source.single": "tx.data"}]
        }
    })";
    ASSERT_TRUE(configure(engine, json));
    EXPECT_TRUE(engine.get_node<Stream::Reader>("udp"));
    EXPECT_TRUE(engine.get_node<Stream::Writer>("udp"));
    EXPECT_FALSE(engine.get_node<Stream::Writer>("rx"));
    EXPECT_FALSE(engine.get_node<Stream::Writer>("missing"));
    Optional<Stream::Writer> writer;
    EXPECT_TRUE(engine.get_node("udp", writer));
    EXPECT_TRUE(writer);
    EXPECT_FALSE(engine.get_node("rx", writer));
    EXPECT_FALSE(writer);

    source_count = 100;
    Bytes reply;
    Driver driver{[&](int frame) {
        if (frame == 1)
        {
            send_datagram(peer, {7, 8}, loopback(port));
        }
        Address from;
        if (read_datagram(peer, reply, from))
        {
            EXPECT_EQ(from.port(), port);
            return !sink_lists.empty();
        }
        return false;
    }, 100};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    EXPECT_EQ(joined(), (Bytes{7, 8}));
    ASSERT_EQ(reply.size(), 2u);
    EXPECT_EQ(reply[0], 0xCD);
}

TEST_F(NetworkNodes, configuration_rejects_bad_dependencies)
{
    struct Case
    {
        char const* nodes;
        char const* order;
        char const* diagnostic;
    };
    Case const cases[] = {
        {R"("rx": {"type": "ReaderNode"})", R"("rx")", "expected 1 node dependencies"},
        {R"("rx": {"type": "ReaderNode", "dependencies": ["udp"]})", R"("rx")", "unknown dependency node"},
        {R"("rx": {"type": "ReaderNode", "dependencies": ["sink"]}, "sink": {"type": "NetSink"})",
         R"("sink", "rx")", "does not provide the contract"},
        {R"("rx": {"type": "ReaderNode", "dependencies": ["tx"]}, "tx": {"type": "WriterNode", "dependencies": ["rx"]})",
         R"("rx", "tx")", "dependency cycle"},
        {R"("rx": {"type": "ReaderNode", "dependencies": ["udp"]}, "udp": {"type": "UDPNode", "config": {"local_port": 1}})",
         R"("rx", "udp")", "must precede node"},
    };

    for (auto const& item : cases)
    {
        FakeClock clock;
        Pipeline::NodeFactory factory{Pipeline::NodeFactory::instance()};
        factory.register_type<UDPNode>("UDPNode", StreamContracts{});
        DuctaEngine<> engine{clock, factory};
        std::string const json = std::string{R"({"nodes": {)"} + item.nodes +
                                 R"(}, "pipeline": {"order": [)" + item.order + "]}}";
        std::vector<std::string> messages;
        EXPECT_FALSE(configure(engine, json, &messages));
        ASSERT_FALSE(messages.empty());
        EXPECT_NE(messages.front().find(item.diagnostic), std::string::npos) << messages.front();
        EXPECT_EQ(engine.node_manager().size(), 0u);
    }
}
