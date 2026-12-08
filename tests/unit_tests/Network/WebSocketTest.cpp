#include <gtest/gtest.h>

#include <algorithm>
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
#include "ducta/Network/Private/Timeout.hpp"
#include "ducta/Network/Private/WebSocket/Connection.hpp"
#include "ducta/Network/Private/WebSocket/Frame.hpp"
#include "ducta/Network/Private/WebSocket/Random.hpp"
#include "ducta/Network/Private/WebSocket/UTF8.hpp"
#include "ducta/Network/Private/WebSocket/Handshake.hpp"
#include "ducta/Network/Private/WebSocket/SHA1.hpp"
#include "ducta/Core/Capacity.hpp"
#include "ducta/Network/WSClientNode.hpp"
#include "ducta/Network/WSServerNode.hpp"
#include "ducta/Stream/ReaderNode.hpp"
#include "ducta/Stream/WriterNode.hpp"
#include "ducta/Pipeline/DeclareNode.hpp"

using namespace ducta;
using namespace ducta::Network;
namespace P = ducta::Network::Private;

namespace WSTest {

using Bytes = std::vector<uint8_t>;

Bytes bytes_of(std::string const& text)
{
    return Bytes(text.begin(), text.end());
}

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
    IO::TOutput<Stream::WriterNode::Packets> packets;
    int frame = 0; // wider than the payload byte: it does not wrap
    uint8_t buffer[2] = {0xCD, 0};
    Span<uint8_t const> packet{buffer, sizeof(buffer)};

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
            packets.set(Stream::WriterNode::Packets{&packet, 1});
        }
    }
    void release()
    {
    }
};

struct TextSource
{
    IO::TOutput<Stream::WriterNode::Packets> packets;

    bool init()
    {
        return true;
    }

    void iterate()
    {
        packets.set(Stream::WriterNode::Packets{&m_packet, 1});
    }

    void release()
    {
    }

private:
    uint8_t const m_bytes[2] = {'o', 'k'};
    Span<uint8_t const> const m_packet{m_bytes, sizeof(m_bytes)};
};

/* All items that came */
inline std::vector<Bytes> sink_items;

struct ListSink
{
    IO::TInput<Stream::Reader::Packets const&> items;

    void init()
    {
    }
    void iterate()
    {
        if (items.ready())
        {
            for (Span<uint8_t const> const& item : items.value())
            {
                sink_items.emplace_back(item.begin(), item.end());
            }
        }
    }
    void release()
    {
    }
};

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

/* The other side of a test: a raw TCP socket that speaks WebSocket by hand */
struct Frame
{
    bool fin;
    uint8_t opcode;
    bool masked;
    Bytes payload;
};

class Peer
{
public:
    TCPSocket socket;
    Bytes rx;

    /* Read what came; false if the connection is closed */
    bool pump()
    {
        uint8_t buffer[4096];
        for (;;)
        {
            auto received = socket.receive(Span<uint8_t>{buffer, sizeof(buffer)}, Chrono::TimestampUS{0});
            if (!received)
            {
                return false;
            }
            if (!*received)
            {
                return true;
            }
            if (**received == 0)
            {
                return false;
            }
            rx.insert(rx.end(), buffer, buffer + **received);
        }
    }

    void write(Bytes const& bytes)
    {
        size_t sent = 0;
        for (int i = 0; i < 1000 && sent < bytes.size(); ++i)
        {
            auto result = socket.send(Span<uint8_t const>{bytes.data() + sent, bytes.size() - sent});
            ASSERT_TRUE(result);
            sent += *result;
            if (sent < bytes.size())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        ASSERT_EQ(sent, bytes.size());
    }

    /* The HTTP head, if it came complete (it is removed from rx) */
    bool take_head(std::string& head)
    {
        size_t const size = P::http_head_size(Span<uint8_t const>{rx.data(), rx.size()});
        if (size == 0)
        {
            return false;
        }
        head.assign(rx.begin(), rx.begin() + static_cast<long>(size));
        rx.erase(rx.begin(), rx.begin() + static_cast<long>(size));
        return true;
    }

    /* One complete frame, unmasked (it is removed from rx) */
    bool take_frame(Frame& frame)
    {
        P::WSFrameHeader header;
        if (P::ws_parse_header(Span<uint8_t const>{rx.data(), rx.size()}, header) != P::WSParse::Complete)
        {
            return false;
        }
        size_t const size = header.header_size + static_cast<size_t>(header.payload_size);
        if (rx.size() < size)
        {
            return false;
        }
        frame.fin = header.fin;
        frame.opcode = header.opcode;
        frame.masked = header.masked;
        frame.payload.assign(rx.begin() + static_cast<long>(header.header_size), rx.begin() + static_cast<long>(size));
        if (header.masked)
        {
            P::ws_apply_mask(frame.payload.data(), frame.payload.size(), header.mask);
        }
        rx.erase(rx.begin(), rx.begin() + static_cast<long>(size));
        return true;
    }

    static Bytes frame_bytes(P::WSOpcode opcode, Bytes const& payload, bool masked, bool fin = true)
    {
        uint8_t const mask[4] = {0x12, 0x34, 0x56, 0x78};
        uint8_t header[P::kWSMaxHeaderBytes];
        size_t const header_size = P::ws_write_header(header, opcode, fin, payload.size(), masked ? mask : nullptr);
        Bytes frame(header, header + header_size);
        Bytes body = payload;
        if (masked)
        {
            P::ws_apply_mask(body.data(), body.size(), mask);
        }
        frame.insert(frame.end(), body.begin(), body.end());
        return frame;
    }

    void send_frame(P::WSOpcode opcode, Bytes const& payload, bool masked, bool fin = true)
    {
        write(frame_bytes(opcode, payload, masked, fin));
    }
};

std::string header_value(std::string const& head, std::string const& name)
{
    ducta::StringView const value = P::http_header(ducta::StringView{head.data(), head.size()},
                                               ducta::StringView{name.data(), name.size()});
    return std::string(value.data(), value.size());
}

} // namespace WSTest

DEFINE_NODE_OUTPUTS(WSTest::ByteSource, ("packets", packets));
DEFINE_NODE_OUTPUTS(WSTest::TextSource, ("packets", packets));
DEFINE_NODE_INPUTS(WSTest::ListSink, ("items", items));
DECLARE_NODE(WsSource, WSTest::ByteSource);
DECLARE_NODE(WsTextSource, WSTest::TextSource);
DECLARE_NODE(WsSink, WSTest::ListSink);
DECLARE_NODE(WsReader, ducta::Stream::ReaderNode);
DECLARE_NODE(WsWriter, ducta::Stream::WriterNode);

namespace {

using namespace WSTest;

#if DUCTA_NETWORK_WEBSOCKET
Pipeline::NodeFactory make_ws_factory()
{
    Pipeline::NodeFactory factory{Pipeline::NodeFactory::instance()};
    using Contracts = Pipeline::ContractList<Stream::Reader, Stream::Writer>;
    factory.register_type<WSClientNode>("WSClientNode", Contracts{});
    factory.register_type<WSServerNode>("WSServerNode", Contracts{});
    return factory;
}

std::string pipeline(std::string const& settings)
{
    std::string const type = settings.find("\"host\"") == std::string::npos ? "WSServerNode" : "WSClientNode";
    return R"({ "nodes": { "source": { "type": "WsSource" }, "sink": { "type": "WsSink" },
        "ws": { "type": ")" + type + R"(", "config": )" + settings + R"( },
        "in": { "type": "WsReader", "dependencies": ["ws"] },
        "out": { "type": "WsWriter", "dependencies": ["ws"] } },
        "pipeline": { "order": ["ws", "in", "source", "sink", "out"],
        "connections": [ { "in.data": "sink.items" }, { "source.packets": "out.data" } ] } })";
}
#endif

bool configure(DuctaEngine<>& engine, std::string const& json)
{
    Configuration::PropTree tree;
    Configuration::Diagnostics diagnostics;
    bool const ok = Configuration::loadJson(StringView{json.data(), json.size()}, tree, diagnostics) &&
                    engine.configure(tree, diagnostics);
    for (Configuration::Diagnostic const& diagnostic : diagnostics)
    {
        ADD_FAILURE() << std::string(diagnostic.message.data(), diagnostic.message.size()) << "\n" << json;
    }
    return ok;
}

Address loopback(uint16_t port)
{
    return *Address::resolve("127.0.0.1", port);
}

uint16_t free_tcp_port()
{
    TCPSocket socket;
    EXPECT_TRUE(socket.listen(Address::any(0)));
    return socket.local_address()->port();
}

/* Starts and finishes a connection of a peer over some frames */
struct Connector
{
    Peer& peer;
    uint16_t port;
    int state = 0; // 0: not started, 1: connecting, 2: connected, 3: failed

    bool step()
    {
        if (state == 0)
        {
            auto started = peer.socket.connect(loopback(port));
            state = !started ? 3 : (*started ? 2 : 1);
        }
        else if (state == 1)
        {
            auto done = peer.socket.finish_connect();
            state = !done ? 0 : (*done ? 2 : 1); // refused: try again (the server listens after init)
        }
        return state == 2;
    }
};

std::string request(std::string const& key, std::string const& extra = "")
{
    return "GET /chat HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
           "Sec-WebSocket-Key: " +
           key + "\r\nSec-WebSocket-Version: 13\r\n" + extra + "\r\n";
}

class WebSocketNodes : public ::testing::Test
{
protected:
    void SetUp() override
    {
        sink_items.clear();
        source_count = 0;
    }
};

} // namespace

// ---------- Parts ----------

TEST(WebSocketParts, sha1_test_vectors)
{
    auto hex = [](std::string const& text) {
        P::SHA1 sha1;
        sha1.update(Span<uint8_t const>{reinterpret_cast<uint8_t const*>(text.data()), text.size()});
        P::SHA1::Digest const digest = sha1.finish();
        std::string out;
        char buffer[3];
        for (uint8_t const byte : digest)
        {
            std::snprintf(buffer, sizeof(buffer), "%02x", byte);
            out += buffer;
        }
        return out;
    };
    EXPECT_EQ(hex(""), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    EXPECT_EQ(hex("abc"), "a9993e364706816aba3e25717850c26c9cd0d89d");
    EXPECT_EQ(hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
              "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    EXPECT_EQ(hex(std::string(1000, 'a')), "291e9a6c66994949b57ba5e650361e98fc36b1ba");
}

TEST(WebSocketParts, base64_test_vectors)
{
    auto b64 = [](std::string const& text) {
        char out[64];
        size_t const size =
            P::base64_encode(Span<uint8_t const>{reinterpret_cast<uint8_t const*>(text.data()), text.size()}, out);
        return std::string(out, size);
    };
    EXPECT_EQ(b64(""), "");
    EXPECT_EQ(b64("f"), "Zg==");
    EXPECT_EQ(b64("fo"), "Zm8=");
    EXPECT_EQ(b64("foo"), "Zm9v");
    EXPECT_EQ(b64("foob"), "Zm9vYg==");
    EXPECT_EQ(b64("fooba"), "Zm9vYmE=");
    EXPECT_EQ(b64("foobar"), "Zm9vYmFy");
}

TEST(WebSocketParts, accept_key_of_rfc_6455)
{
    P::WSKeyText const accept = P::ws_accept_key("dGhlIHNhbXBsZSBub25jZQ==");
    EXPECT_EQ(std::string(accept.data(), accept.size()), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}

TEST(WebSocketParts, frame_headers_of_rfc_6455)
{
    /* RFC 6455, 5.7: unmasked "Hello" and masked "Hello" */
    uint8_t header[P::kWSMaxHeaderBytes];
    ASSERT_EQ(P::ws_write_header(header, P::WSOpcode::Text, true, 5, nullptr), 2u);
    EXPECT_EQ(header[0], 0x81);
    EXPECT_EQ(header[1], 0x05);

    uint8_t const mask[4] = {0x37, 0xfa, 0x21, 0x3d};
    Bytes masked{0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d, 0x7f, 0x9f, 0x4d, 0x51, 0x58};
    P::WSFrameHeader parsed;
    ASSERT_EQ(P::ws_parse_header(Span<uint8_t const>{masked.data(), masked.size()}, parsed), P::WSParse::Complete);
    EXPECT_TRUE(parsed.fin);
    EXPECT_EQ(parsed.opcode, 0x1);
    EXPECT_TRUE(parsed.masked);
    EXPECT_EQ(parsed.payload_size, 5u);
    EXPECT_EQ(parsed.header_size, 6u);
    P::ws_apply_mask(masked.data() + 6, 5, mask);
    EXPECT_EQ(std::string(masked.begin() + 6, masked.end()), "Hello");

    /* 256 bytes and 64 KiB lengths (RFC 6455, 5.7) */
    ASSERT_EQ(P::ws_write_header(header, P::WSOpcode::Binary, true, 256, nullptr), 4u);
    EXPECT_EQ((Bytes{header, header + 4}), (Bytes{0x82, 0x7E, 0x01, 0x00}));
    ASSERT_EQ(P::ws_write_header(header, P::WSOpcode::Binary, true, 65536, nullptr), 10u);
    EXPECT_EQ((Bytes{header, header + 10}), (Bytes{0x82, 0x7F, 0, 0, 0, 0, 0, 1, 0, 0}));
}

TEST(WebSocketParts, frame_header_parse_round_trip)
{
    uint8_t const mask[4] = {1, 2, 3, 4};
    for (uint64_t const size : {0ull, 125ull, 126ull, 65535ull, 65536ull, 1ull << 40})
    {
        for (bool const masked : {false, true})
        {
            uint8_t header[P::kWSMaxHeaderBytes];
            size_t const written =
                P::ws_write_header(header, P::WSOpcode::Binary, false, size, masked ? mask : nullptr);
            P::WSFrameHeader parsed;
            for (size_t cut = 0; cut < written; ++cut)
            {
                EXPECT_EQ(P::ws_parse_header(Span<uint8_t const>{header, cut}, parsed), P::WSParse::Incomplete);
            }
            ASSERT_EQ(P::ws_parse_header(Span<uint8_t const>{header, written}, parsed), P::WSParse::Complete);
            EXPECT_FALSE(parsed.fin);
            EXPECT_EQ(parsed.payload_size, size);
            EXPECT_EQ(parsed.masked, masked);
            EXPECT_EQ(parsed.header_size, written);
        }
    }

    uint8_t const reserved[2] = {0xC2, 0x00};
    P::WSFrameHeader parsed;
    EXPECT_EQ(P::ws_parse_header(Span<uint8_t const>{reserved, 2}, parsed), P::WSParse::Invalid);
}

TEST(WebSocketParts, http_headers)
{
    std::string const head = "GET / HTTP/1.1\r\nHost: x\r\nupgrade:  WebSocket \r\n"
                             "Sec-WebSocket-Protocol: a, foxglove.websocket.v1\r\n\r\n";
    ducta::StringView const view{head.data(), head.size()};
    EXPECT_EQ(P::http_first_line(view), ducta::StringView{"GET / HTTP/1.1"});
    EXPECT_EQ(P::http_header(view, "Upgrade"), ducta::StringView{"WebSocket"});
    EXPECT_TRUE(P::http_list_has(P::http_header(view, "upgrade"), "websocket"));
    EXPECT_TRUE(P::http_list_has(P::http_header(view, "Sec-WebSocket-Protocol"), "foxglove.websocket.v1"));
    EXPECT_FALSE(P::http_list_has(P::http_header(view, "Sec-WebSocket-Protocol"), "b"));
    EXPECT_TRUE(P::http_header(view, "Missing").empty());
}

TEST(WebSocketParts, payload_lengths_must_use_the_shortest_form)
{
    uint8_t const short16[] = {0x82, 0x7E, 0x00, 0x7D};                         // 125 in the 16-bit form
    uint8_t const short64[] = {0x82, 0x7F, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};        // 65535 in the 64-bit form
    uint8_t const right16[] = {0x82, 0x7E, 0x00, 0x7E};                         // 126
    P::WSFrameHeader header;
    EXPECT_EQ(P::ws_parse_header(Span<uint8_t const>{short16, 4}, header), P::WSParse::Invalid);
    EXPECT_EQ(P::ws_parse_header(Span<uint8_t const>{short64, 10}, header), P::WSParse::Invalid);
    EXPECT_EQ(P::ws_parse_header(Span<uint8_t const>{right16, 4}, header), P::WSParse::Complete);
}

TEST(WebSocketParts, keys_must_be_base64_of_16_bytes)
{
    EXPECT_TRUE(P::ws_key_valid("dGhlIHNhbXBsZSBub25jZQ=="));
    EXPECT_FALSE(P::ws_key_valid("dGhlIHNhbXBsZSBub25jZR=="));  // the last bits are not zero
    EXPECT_FALSE(P::ws_key_valid("dGhlIHNhbXBsZSBub25jZQ="));   // 23 characters
    EXPECT_FALSE(P::ws_key_valid("dGhlIHNhbXBsZSBub25j*Q=="));  // not Base64
    EXPECT_FALSE(P::ws_key_valid("dGhlIHNhbXBsZSBub25jZQAA"));  // no padding: 18 bytes
}

TEST(WebSocketParts, utf8_check)
{
    auto valid = [](std::vector<uint8_t> const& bytes) { return P::utf8_valid(bytes.data(), bytes.size()); };
    EXPECT_TRUE(valid({}));
    EXPECT_TRUE(valid({'a', 0xD0, 0xBF, 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98, 0x80})); // a, п, €, 😀
    EXPECT_FALSE(valid({0xC3, 0x28}));             // a bad continuation byte
    EXPECT_FALSE(valid({0xC0, 0xAF}));             // overlong
    EXPECT_FALSE(valid({0xED, 0xA0, 0x80}));       // a surrogate
    EXPECT_FALSE(valid({0xF4, 0x90, 0x80, 0x80})); // above U+10FFFF
    EXPECT_FALSE(valid({0xE2, 0x82}));             // cut
}

TEST(WebSocketParts, close_statuses_on_the_wire)
{
    for (uint16_t const status : {1000, 1001, 1002, 1003, 1007, 1008, 1009, 1010, 1011, 3000, 4999})
    {
        EXPECT_TRUE(P::ws_close_status_valid(status)) << status;
    }
    for (uint16_t const status : {0, 999, 1004, 1005, 1006, 1015, 1016, 2999, 5000})
    {
        EXPECT_FALSE(P::ws_close_status_valid(status)) << status;
    }
}

TEST(WebSocketParts, subprotocols_are_case_sensitive)
{
    EXPECT_FALSE(P::http_list_has("CHAT, x", "chat", true));
    EXPECT_TRUE(P::http_list_has("x, chat", "chat", true));
    EXPECT_TRUE(P::http_list_has("CHAT", "chat")); // Upgrade and Connection ignore the case
}

TEST(WebSocketParts, timeouts_round_up_without_overflow)
{
    using P::timeout_milliseconds;
    EXPECT_EQ(timeout_milliseconds(Chrono::TimestampUS{-5}), 0);
    EXPECT_EQ(timeout_milliseconds(Chrono::TimestampUS{0}), 0);
    EXPECT_EQ(timeout_milliseconds(Chrono::TimestampUS{1}), 1);
    EXPECT_EQ(timeout_milliseconds(Chrono::TimestampUS{1000}), 1);
    EXPECT_EQ(timeout_milliseconds(Chrono::TimestampUS{1001}), 2);
    EXPECT_EQ(timeout_milliseconds(Chrono::TimestampUS::max()), 0x7FFFFFFF);
}

TEST(WebSocketParts, secure_random_bytes_differ)
{
    uint8_t a[16] = {};
    uint8_t b[16] = {};
    ASSERT_TRUE(P::secure_random(a, sizeof(a)));
    ASSERT_TRUE(P::secure_random(b, sizeof(b)));
    EXPECT_NE(std::vector<uint8_t>(a, a + 16), std::vector<uint8_t>(b, b + 16));
}

#if DUCTA_NETWORK_WEBSOCKET

// ---------- Server ----------

TEST_F(WebSocketNodes, server_handshake_messages_fragments_ping_and_close)
{
    uint16_t const port = free_tcp_port();
    source_count = 100000;

    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "local_port": )" + std::to_string(port) +
                                           R"(, "subprotocol": "foxglove.websocket.v1" })")));

    Peer peer;
    Connector connector{peer, port};
    std::string head;
    std::vector<Frame> frames;
    int phase = 0;
    bool closed = false;
    Driver driver{[&](int) {
        if (phase == 0 && connector.step())
        {
            peer.write(bytes_of(request("dGhlIHNhbXBsZSBub25jZQ==",
                                        "Sec-WebSocket-Protocol: other, foxglove.websocket.v1\r\n")));
            phase = 1;
        }
        if (phase >= 1)
        {
            closed = !peer.pump() || closed;
        }
        if (phase == 1 && peer.take_head(head))
        {
            peer.send_frame(P::WSOpcode::Text, bytes_of("hello"), true);
            peer.send_frame(P::WSOpcode::Binary, {1, 2}, true, false);
            peer.send_frame(P::WSOpcode::Ping, bytes_of("p"), true);
            peer.send_frame(P::WSOpcode::Continuation, {3}, true);
            phase = 2;
        }
        Frame frame;
        while (phase >= 2 && peer.take_frame(frame))
        {
            frames.push_back(frame);
        }
        if (phase == 2 && sink_items.size() >= 2 && frames.size() >= 4)
        {
            peer.send_frame(P::WSOpcode::Close, {0x03, 0xE8}, true);
            phase = 3;
        }
        return phase == 3 && closed;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);

    EXPECT_EQ(P::http_first_line(ducta::StringView{head.data(), head.size()}),
              ducta::StringView{"HTTP/1.1 101 Switching Protocols"});
    EXPECT_EQ(header_value(head, "Sec-WebSocket-Accept"), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
    EXPECT_EQ(header_value(head, "Sec-WebSocket-Protocol"), "foxglove.websocket.v1");

    ASSERT_EQ(sink_items.size(), 2u);
    EXPECT_EQ(sink_items[0], bytes_of("hello"));
    EXPECT_EQ(sink_items[1], (Bytes{1, 2, 3}));

    bool pong = false;
    int binary = 0;
    bool close_answer = false;
    for (Frame const& frame : frames)
    {
        EXPECT_FALSE(frame.masked); // a server does not mask
        EXPECT_TRUE(frame.fin);
        pong = pong || (frame.opcode == 0xA && frame.payload == bytes_of("p"));
        if (frame.opcode == 0x2)
        {
            ++binary;
            ASSERT_EQ(frame.payload.size(), 2u);
            EXPECT_EQ(frame.payload[0], 0xCD);
        }
        close_answer = close_answer || (frame.opcode == 0x8 && frame.payload == Bytes{0x03, 0xE8});
    }
    EXPECT_TRUE(pong);
    EXPECT_GT(binary, 0);
    EXPECT_TRUE(close_answer);
    EXPECT_TRUE(closed);
}

TEST_F(WebSocketNodes, server_sends_text_to_all_clients)
{
    uint16_t const port = free_tcp_port();
    source_count = 100000;

    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "local_port": )" + std::to_string(port) +
                                           R"(, "format": "text" })")));

    size_t const count = DUCTA_MAX_WS_CLIENTS;
    std::vector<Peer> peers(count);
    std::vector<Connector> connectors;
    for (Peer& peer : peers)
    {
        connectors.push_back(Connector{peer, port});
    }
    std::vector<int> phases(count, 0);
    std::vector<int> texts(count, 0);
    Driver driver{[&](int) {
        bool done = true;
        for (size_t i = 0; i < count; ++i)
        {
            if (phases[i] == 0 && connectors[i].step())
            {
                peers[i].write(bytes_of(request("dGhlIHNhbXBsZSBub25jZQ==")));
                phases[i] = 1;
            }
            std::string head;
            if (phases[i] >= 1)
            {
                peers[i].pump();
            }
            if (phases[i] == 1 && peers[i].take_head(head))
            {
                phases[i] = 2;
            }
            Frame frame;
            while (phases[i] == 2 && peers[i].take_frame(frame))
            {
                texts[i] += frame.opcode == 0x1 ? 1 : 0;
            }
            done = done && texts[i] >= 3;
        }
        return done;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    for (size_t i = 0; i < count; ++i)
    {
        EXPECT_GE(texts[i], 3) << "client " << i;
    }
}

TEST_F(WebSocketNodes, server_answers_400_to_a_request_that_is_not_websocket)
{
    uint16_t const port = free_tcp_port();
    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "local_port": )" + std::to_string(port) + " }")));

    Peer peer;
    Connector connector{peer, port};
    std::string head;
    bool sent = false;
    bool closed = false;
    Driver driver{[&](int) {
        if (!sent && connector.step())
        {
            peer.write(bytes_of("GET / HTTP/1.1\r\nHost: x\r\n\r\n"));
            sent = true;
        }
        if (sent)
        {
            closed = !peer.pump() || closed;
            peer.take_head(head);
        }
        return closed;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    EXPECT_EQ(P::http_first_line(ducta::StringView{head.data(), head.size()}), ducta::StringView{"HTTP/1.1 400 Bad Request"});
    EXPECT_TRUE(closed);
}

TEST_F(WebSocketNodes, server_closes_on_an_unmasked_client_frame)
{
    uint16_t const port = free_tcp_port();
    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "local_port": )" + std::to_string(port) + " }")));

    Peer peer;
    Connector connector{peer, port};
    std::string head;
    int phase = 0;
    bool closed = false;
    Frame close;
    bool got_close = false;
    Driver driver{[&](int) {
        if (phase == 0 && connector.step())
        {
            peer.write(bytes_of(request("dGhlIHNhbXBsZSBub25jZQ==")));
            phase = 1;
        }
        if (phase >= 1)
        {
            closed = !peer.pump() || closed;
        }
        if (phase == 1 && peer.take_head(head))
        {
            peer.send_frame(P::WSOpcode::Text, bytes_of("x"), false);
            phase = 2;
        }
        Frame frame;
        while (phase == 2 && peer.take_frame(frame))
        {
            if (frame.opcode == 0x8)
            {
                close = frame;
                got_close = true;
            }
        }
        return closed;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    ASSERT_TRUE(got_close);
    EXPECT_EQ(close.payload, (Bytes{0x03, 0xEA})); // 1002: protocol error
    EXPECT_TRUE(sink_items.empty());
}

#if !defined(DUCTA_USE_EMBEDDED_BACKEND)
TEST_F(WebSocketNodes, server_receives_a_large_message)
{
    uint16_t const port = free_tcp_port();
    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "local_port": )" + std::to_string(port) + " }")));

    Bytes large(200000);
    for (size_t i = 0; i < large.size(); ++i)
    {
        large[i] = static_cast<uint8_t>(i * 7);
    }

    Peer peer;
    Connector connector{peer, port};
    std::string head;
    int phase = 0;
    std::thread writer; // joined before the test can leave
    Driver driver{[&](int) {
        if (phase == 0 && connector.step())
        {
            peer.write(bytes_of(request("dGhlIHNhbXBsZSBub25jZQ==")));
            phase = 1;
        }
        if (phase >= 1)
        {
            peer.pump();
        }
        if (phase == 1 && peer.take_head(head))
        {
            writer = std::thread([&peer, &large]() { peer.send_frame(P::WSOpcode::Binary, large, true); });
            phase = 2;
        }
        return !sink_items.empty();
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    if (writer.joinable())
    {
        writer.join();
    }
    ASSERT_EQ(sink_items.size(), 1u);
    EXPECT_EQ(sink_items[0], large);
}
#endif

// ---------- Client ----------

TEST_F(WebSocketNodes, client_handshake_and_messages_both_ways)
{
    TCPSocket server;
    ASSERT_TRUE(server.listen(loopback(0)));
    uint16_t const port = server.local_address()->port();
    source_count = 100000;

    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "host": "127.0.0.1", "port": )" +
                                           std::to_string(port) +
                                           R"(, "path": "/feed", "subprotocol": "foxglove.websocket.v1" })")));

    Peer peer;
    std::string head;
    int phase = 0;
    std::vector<Frame> frames;
    Driver driver{[&](int) {
        if (phase == 0)
        {
            auto accepted = server.accept(peer.socket);
            phase = accepted && *accepted ? 1 : 0;
        }
        if (phase >= 1)
        {
            peer.pump();
        }
        if (phase == 1 && peer.take_head(head))
        {
            std::string const key = header_value(head, "Sec-WebSocket-Key");
            P::WSKeyText const accept = P::ws_accept_key(ducta::StringView{key.data(), key.size()});
            peer.write(bytes_of("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                "Sec-WebSocket-Accept: " +
                                std::string(accept.data(), accept.size()) +
                                "\r\nSec-WebSocket-Protocol: foxglove.websocket.v1\r\n\r\n"));
            peer.send_frame(P::WSOpcode::Binary, {7, 8, 9}, false);
            phase = 2;
        }
        Frame frame;
        while (phase == 2 && peer.take_frame(frame))
        {
            frames.push_back(frame);
        }
        return !sink_items.empty() && frames.size() >= 3;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);

    EXPECT_EQ(P::http_first_line(ducta::StringView{head.data(), head.size()}), ducta::StringView{"GET /feed HTTP/1.1"});
    EXPECT_EQ(header_value(head, "Host"), "127.0.0.1:" + std::to_string(port));
    EXPECT_EQ(header_value(head, "Sec-WebSocket-Version"), "13");
    EXPECT_EQ(header_value(head, "Sec-WebSocket-Protocol"), "foxglove.websocket.v1");
    EXPECT_EQ(header_value(head, "Sec-WebSocket-Key").size(), 24u);

    ASSERT_EQ(sink_items.size(), 1u);
    EXPECT_EQ(sink_items[0], (Bytes{7, 8, 9}));
    for (Frame const& frame : frames)
    {
        EXPECT_TRUE(frame.masked); // a client masks
        EXPECT_EQ(frame.opcode, 0x2);
        ASSERT_EQ(frame.payload.size(), 2u);
        EXPECT_EQ(frame.payload[0], 0xCD);
    }
}

TEST_F(WebSocketNodes, client_with_a_wrong_accept_connects_again)
{
    TCPSocket server;
    ASSERT_TRUE(server.listen(loopback(0)));
    uint16_t const port = server.local_address()->port();

    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "host": "127.0.0.1", "port": )" +
                                           std::to_string(port) + R"(, "retry_frames": 1 })")));

    int requests = 0;
    Peer peer;
    bool active = false;
    Driver driver{[&](int) {
        if (!active)
        {
            auto accepted = server.accept(peer.socket);
            active = accepted && *accepted;
            peer.rx.clear();
        }
        if (active)
        {
            bool const open = peer.pump();
            std::string head;
            if (peer.take_head(head))
            {
                ++requests;
                peer.write(bytes_of("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: "
                                    "Upgrade\r\nSec-WebSocket-Accept: wrong\r\n\r\n"));
            }
            if (!open)
            {
                peer.socket.close();
                active = false;
            }
        }
        return requests >= 2;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    EXPECT_GE(requests, 2);
    EXPECT_TRUE(sink_items.empty());
}

// ---------- Both ----------

TEST_F(WebSocketNodes, client_node_talks_to_server_node)
{
    uint16_t const port = free_tcp_port();
    source_count = 100000;

    /* The client sends data to the server in the same pipeline. */
    std::string const json = R"({ "nodes": { "source": { "type": "WsSource" }, "sink": { "type": "WsSink" },
      "server": { "type": "WSServerNode", "config": { "local_port": )" +
                             std::to_string(port) + R"( } },
      "client": { "type": "WSClientNode", "config": { "host": "127.0.0.1", "port": )" +
                             std::to_string(port) + R"(, "retry_frames": 1 } },
      "in": { "type": "WsReader", "dependencies": ["server"] },
      "client_out": { "type": "WsWriter", "dependencies": ["client"] } },
      "pipeline": { "order": ["server", "in", "client", "source", "sink", "client_out"],
        "connections": [ { "in.data": "sink.items" }, { "source.packets": "client_out.data" } ] } })";

    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, json));
    EXPECT_EQ(engine.run(Driver{[](int) { return sink_items.size() >= 3; }}), EXIT_SUCCESS);

    ASSERT_GE(sink_items.size(), 3u);
    for (Bytes const& item : sink_items)
    {
        ASSERT_EQ(item.size(), 2u);
        EXPECT_EQ(item[0], 0xCD);
    }
}


// ---------- Review fixes ----------

namespace {

struct Session
{
    std::string head;
    std::vector<Frame> frames;
    bool closed = false;
};

/* A client by hand: sends the request, then after the answer the frames of `after`, and reads
 * until the server closes or `stop` is true */
Session run_server_session(uint16_t port, std::string const& json, std::string const& request_text,
                           std::function<void(Peer&)> after, std::function<bool(Session const&)> stop,
                           int max_frames)
{
    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    EXPECT_TRUE(configure(engine, json));

    Session session;
    Peer peer;
    Connector connector{peer, port};
    int phase = 0;
    Driver driver{[&](int) {
        if (phase == 0 && connector.step())
        {
            peer.write(bytes_of(request_text));
            phase = 1;
        }
        if (phase >= 1 && peer.socket.is_open())
        {
            session.closed = !peer.pump() || session.closed;
        }
        if (phase == 1 && peer.take_head(session.head))
        {
            if (after && session.head.find(" 101 ") != std::string::npos)
            {
                after(peer);
            }
            phase = 2;
        }
        Frame frame;
        while (phase == 2 && peer.take_frame(frame))
        {
            session.frames.push_back(frame);
        }
        return session.closed || (stop && stop(session));
    }};
    driver.max_frames = max_frames;
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    return session;
}

Session server_session(uint16_t port, std::string const& receiver_config, std::string const& request_text,
                       std::function<void(Peer&)> after = {},
                       std::function<bool(Session const&)> stop = {}, int max_frames = 1500)
{
    return run_server_session(port, pipeline(receiver_config), request_text, after, stop, max_frames);
}

std::string server_config(uint16_t port, std::string const& extra = "")
{
    return R"({ "local_port": )" + std::to_string(port) + extra + " }";
}

} // namespace

TEST_F(WebSocketNodes, server_without_reader_answers_ping_in_one_iteration)
{
    uint16_t const port = free_tcp_port();
    auto const json = R"({ "nodes": {
        "ws": { "type": "WSServerNode", "config": )" +
        server_config(port, R"(, "discard_incoming": true)") + R"( } },
        "pipeline": { "order": ["ws"], "connections": [] } })";

    bool sent = false;
    int checks_after_batch = 0;
    Session const session = run_server_session(port, json, request("dGhlIHNhbXBsZSBub25jZQ=="),
        [&](Peer& peer) {
            Bytes batch;
            auto const message = Peer::frame_bytes(P::WSOpcode::Binary, {1}, true);
            for (size_t i = 0; i <= DUCTA_MAX_RECEIVED_PER_FRAME; ++i)
            {
                batch.insert(batch.end(), message.begin(), message.end());
            }
            auto const ping = Peer::frame_bytes(P::WSOpcode::Ping, {'p'}, true);
            batch.insert(batch.end(), ping.begin(), ping.end());
            auto const close = Peer::frame_bytes(P::WSOpcode::Close, {0x03, 0xE8}, true);
            batch.insert(batch.end(), close.begin(), close.end());
            peer.write(batch);
            /* Give TCP time to deliver the batch while the pipeline is paused. */
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            sent = true;
        },
        [&](Session const&) {
            /* Stop at the first check after the node receives the batch. */
            return sent && ++checks_after_batch == 2;
        }, 100);

    ASSERT_TRUE(sent);
    ASSERT_EQ(session.frames.size(), 2u);
    EXPECT_EQ(session.frames[0].opcode, 0xA);
    EXPECT_EQ(session.frames[0].payload, (Bytes{'p'}));
    EXPECT_EQ(session.frames[1].opcode, 0x8);
    EXPECT_EQ(session.frames[1].payload, (Bytes{0x03, 0xE8}));
}

TEST_F(WebSocketNodes, writers_send_text_and_binary_on_one_socket)
{
    uint16_t const port = free_tcp_port();
    auto const json = R"({ "nodes": {
        "ws": { "type": "WSServerNode", "config": )" +
        server_config(port, R"(, "format": "text", "discard_incoming": true)") + R"( },
        "source": { "type": "WsTextSource" },
        "binary": { "type": "WsWriter", "dependencies": ["ws"], "config": { "format": "binary" } },
        "text": { "type": "WsWriter", "dependencies": ["ws"], "config": { "format": "text" } },
        "default": { "type": "WsWriter", "dependencies": ["ws"] } },
        "pipeline": { "order": ["ws", "source", "binary", "text", "default"],
        "connections": [ { "source.packets": "binary.data" }, { "source.packets": "text.data" },
                         { "source.packets": "default.data" } ] } })";

    Session const session = run_server_session(port, json, request("dGhlIHNhbXBsZSBub25jZQ=="), {},
        [](Session const& received) { return received.frames.size() >= 3; }, 100);
    ASSERT_GE(session.frames.size(), 3u);
    EXPECT_EQ(session.frames[0].opcode, 0x2);
    EXPECT_EQ(session.frames[1].opcode, 0x1);
    EXPECT_EQ(session.frames[2].opcode, 0x1);
    for (size_t i = 0; i < 3; ++i)
    {
        EXPECT_EQ(session.frames[i].payload, bytes_of("ok"));
    }
}

namespace {

/* Status of the close frame of the server; 0 if none */
int close_status(Session const& session)
{
    for (Frame const& frame : session.frames)
    {
        if (frame.opcode == 0x8 && frame.payload.size() >= 2)
        {
            return (frame.payload[0] << 8) | frame.payload[1];
        }
    }
    return 0;
}

std::string status_line(Session const& session)
{
    return std::string(P::http_first_line(ducta::StringView{session.head.data(), session.head.size()}).data(),
                       P::http_first_line(ducta::StringView{session.head.data(), session.head.size()}).size());
}

std::string const kKey = "dGhlIHNhbXBsZSBub25jZQ==";

} // namespace

TEST_F(WebSocketNodes, server_refuses_requests_that_are_not_correct_upgrades)
{
    struct Case
    {
        std::string request;
        std::string status;
    };
    std::string const base_headers = "Upgrade: websocket\r\nConnection: Upgrade\r\n";
    std::vector<Case> const cases{
        {"GET / HTTP/1.0\r\nHost: x\r\n" + base_headers + "Sec-WebSocket-Key: " + kKey +
             "\r\nSec-WebSocket-Version: 13\r\n\r\n",
         "HTTP/1.1 400 Bad Request"},
        {"GET / HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nSec-WebSocket-Key: " + kKey +
             "\r\nSec-WebSocket-Version: 13\r\n\r\n",
         "HTTP/1.1 400 Bad Request"}, // no Connection: Upgrade
        {"GET / HTTP/1.1\r\n" + base_headers + "Sec-WebSocket-Key: " + kKey + "\r\nSec-WebSocket-Version: 13\r\n\r\n",
         "HTTP/1.1 400 Bad Request"}, // no Host
        {"GET / HTTP/1.1\r\nHost: x\r\n" + base_headers +
             "Sec-WebSocket-Key: 123456789012345678901234\r\nSec-WebSocket-Version: 13\r\n\r\n",
         "HTTP/1.1 400 Bad Request"}, // a key that is not 16 bytes
        {"GET / HTTP/1.1\r\nHost: x\r\n" + base_headers + "Sec-WebSocket-Key: " + kKey +
             "\r\nSec-WebSocket-Version: 8\r\n\r\n",
         "HTTP/1.1 426 Upgrade Required"},
    };
    for (Case const& c : cases)
    {
        uint16_t const port = free_tcp_port();
        Session const session = server_session(port, server_config(port), c.request);
        EXPECT_EQ(status_line(session), c.status) << c.request;
        EXPECT_TRUE(session.closed) << c.request;
        if (c.status.find("426") != std::string::npos)
        {
            EXPECT_EQ(header_value(session.head, "Sec-WebSocket-Version"), "13");
        }
    }
}

TEST_F(WebSocketNodes, server_selects_a_subprotocol_only_with_the_same_case)
{
    uint16_t const port = free_tcp_port();
    Session const session = server_session(
        port, server_config(port, R"(, "subprotocol": "foxglove.websocket.v1")"),
        request(kKey, "Sec-WebSocket-Protocol: FOXGLOVE.websocket.v1\r\n"), {},
        [](Session const& s) { return !s.head.empty(); });
    EXPECT_EQ(status_line(session), "HTTP/1.1 101 Switching Protocols");
    EXPECT_EQ(header_value(session.head, "Sec-WebSocket-Protocol"), "");
}

TEST_F(WebSocketNodes, server_checks_text_utf8_across_fragments)
{
    uint16_t const port = free_tcp_port();
    /* "п" (D0 BF) split between two fragments is valid; C3 28 is not */
    Session const session = server_session(
        port, server_config(port), request(kKey),
        [](Peer& peer) {
            peer.send_frame(P::WSOpcode::Text, {'a', 0xD0}, true, false);
            peer.send_frame(P::WSOpcode::Continuation, {0xBF}, true, true);
            peer.send_frame(P::WSOpcode::Text, {0xC3, 0x28}, true);
        });
    EXPECT_EQ(close_status(session), 1007);
    ASSERT_EQ(sink_items.size(), 1u);
    EXPECT_EQ(sink_items[0], (Bytes{'a', 0xD0, 0xBF}));
}

TEST_F(WebSocketNodes, server_checks_close_frames)
{
    struct Case
    {
        Bytes payload;
        int answer;
    };
    std::vector<Case> const cases{
        {{0x03}, 1002},                   // one byte
        {{0x03, 0xED}, 1002},             // 1005 must not be on the wire
        {{0x03, 0xE8, 0xC3, 0x28}, 1007}, // a reason that is not UTF-8
        {{0x0B, 0xB8, 'o', 'k'}, 3000},   // a correct status is echoed
        {{}, 1000},
    };
    for (Case const& c : cases)
    {
        uint16_t const port = free_tcp_port();
        Session const session = server_session(port, server_config(port), request(kKey), [&c](Peer& peer) {
            peer.send_frame(P::WSOpcode::Close, c.payload, true);
        });
        EXPECT_EQ(close_status(session), c.answer);
        EXPECT_TRUE(session.closed);
    }
}

TEST_F(WebSocketNodes, server_closes_on_a_length_that_is_not_the_shortest)
{
    uint16_t const port = free_tcp_port();
    Session const session = server_session(port, server_config(port), request(kKey), [](Peer& peer) {
        /* 1 byte in the 16-bit form, masked */
        peer.write(Bytes{0x82, 0xFE, 0x00, 0x01, 1, 2, 3, 4, 0x55});
    });
    EXPECT_EQ(close_status(session), 1002);
    EXPECT_TRUE(sink_items.empty());
}

TEST_F(WebSocketNodes, server_delivers_the_messages_that_came_before_the_tcp_end)
{
    uint16_t const port = free_tcp_port();
    Session const session = server_session(
        port, server_config(port), request(kKey),
        [](Peer& peer) {
            peer.send_frame(P::WSOpcode::Binary, {1}, true);
            peer.send_frame(P::WSOpcode::Binary, {2}, true);
            peer.send_frame(P::WSOpcode::Binary, {3}, true);
            peer.socket.close(); // no close frame: only the TCP end
        },
        [](Session const&) { return sink_items.size() >= 3; }, 500);
    ASSERT_EQ(sink_items.size(), 3u);
    EXPECT_EQ(sink_items[2], Bytes{3});
}

TEST_F(WebSocketNodes, server_parses_many_small_fragments_quickly)
{
    uint16_t const port = free_tcp_port();
    size_t const count = 20000;
    Bytes stream;
    for (size_t i = 0; i < count; ++i)
    {
        bool const first = i == 0;
        bool const last = i + 1 == count;
        stream.insert(stream.end(), {static_cast<uint8_t>((last ? 0x80 : 0x00) | (first ? 0x2 : 0x0)), 0x80,
                                     0, 0, 0, 0}); // empty masked fragments
    }
    std::thread writer;
    auto const start = std::chrono::steady_clock::now();
    Session const session = server_session(
        port, server_config(port), request(kKey),
        [&](Peer& peer) { writer = std::thread([&peer, &stream]() { peer.write(stream); }); },
        [](Session const&) { return !sink_items.empty(); }, 3000);
    if (writer.joinable())
    {
        writer.join();
    }
    auto const seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    ASSERT_EQ(sink_items.size(), 1u);
    EXPECT_TRUE(sink_items[0].empty());
    EXPECT_LT(seconds, 5.0);
}

TEST_F(WebSocketNodes, server_closes_a_connection_without_a_handshake)
{
    /* An idle TCP connection must not keep a place: after the timeout a real client gets in */
    uint16_t const port = free_tcp_port();
    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(server_config(port))));

    std::vector<Peer> idle(DUCTA_MAX_WS_CLIENTS);
    std::vector<Connector> idle_connectors;
    for (Peer& peer : idle)
    {
        idle_connectors.push_back(Connector{peer, port});
    }
    Peer client;
    Connector connector{client, port};
    std::string head;
    bool idle_closed = false;
    int phase = 0;
    auto const start = std::chrono::steady_clock::now();
    Driver driver{[&](int) {
        bool all = true;
        for (Connector& c : idle_connectors)
        {
            all = c.step() && all;
        }
        if (phase == 0 && all)
        {
            phase = 1;
        }
        if (phase == 1 && connector.step())
        {
            client.write(bytes_of(request(kKey)));
            phase = 2;
        }
        if (phase >= 1)
        {
            for (Peer& peer : idle)
            {
                idle_closed = !peer.pump() || idle_closed;
            }
        }
        if (phase == 2)
        {
            client.pump();
            client.take_head(head);
        }
        return !head.empty();
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    auto const seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    EXPECT_TRUE(idle_closed);
    EXPECT_EQ(status_line(Session{head, {}, false}), "HTTP/1.1 101 Switching Protocols");
    EXPECT_GE(seconds, DUCTA_WS_HANDSHAKE_TIMEOUT_MS / 1000.0 * 0.9);
}

#if DUCTA_MAX_WS_CLIENTS >= 2
TEST_F(WebSocketNodes, a_busy_client_does_not_starve_the_others)
{
    uint16_t const port = free_tcp_port();
    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(server_config(port))));

    Peer busy;
    Peer quiet;
    Connector busy_connector{busy, port};
    Connector quiet_connector{quiet, port};
    std::string busy_head;
    std::string quiet_head;
    int phase = 0;
    Driver driver{[&](int) {
        if (phase == 0 && busy_connector.step() && quiet_connector.step())
        {
            busy.write(bytes_of(request(kKey)));
            quiet.write(bytes_of(request(kKey)));
            phase = 1;
        }
        if (phase >= 1)
        {
            busy.pump();
            quiet.pump();
        }
        if (phase == 1 && busy.take_head(busy_head) + quiet.take_head(quiet_head) >= 0 && !busy_head.empty() &&
            !quiet_head.empty())
        {
            for (int i = 0; i < 20 * DUCTA_MAX_RECEIVED_PER_FRAME; ++i)
            {
                busy.send_frame(P::WSOpcode::Binary, {0xB0}, true);
            }
            quiet.send_frame(P::WSOpcode::Binary, {0x0A}, true);
            phase = 2;
        }
        for (Bytes const& item : sink_items)
        {
            if (item == Bytes{0x0A})
            {
                return true;
            }
        }
        return false;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);

    size_t position = sink_items.size();
    for (size_t i = 0; i < sink_items.size(); ++i)
    {
        if (sink_items[i] == Bytes{0x0A})
        {
            position = i;
        }
    }
    ASSERT_LT(position, sink_items.size());
    EXPECT_LT(position, static_cast<size_t>(3 * DUCTA_MAX_RECEIVED_PER_FRAME));
}
#endif

TEST_F(WebSocketNodes, client_checks_the_answer_of_the_server)
{
    struct Case
    {
        std::string status;
        std::string extra;
    };
    std::vector<Case> const cases{
        {"HTTP/1.1 1010 Invalid", ""},
        {"HTTP/1.1 101 Switching Protocols", "Sec-WebSocket-Protocol: other\r\n"},    // not asked for
        {"HTTP/1.1 101 Switching Protocols", "Sec-WebSocket-Extensions: deflate\r\n"}, // not asked for
        {"HTTP/1.1 101 Switching Protocols", "@no-connection"},
    };
    for (Case const& c : cases)
    {
        TCPSocket server;
        ASSERT_TRUE(server.listen(loopback(0)));
        uint16_t const port = server.local_address()->port();
        sink_items.clear();
        source_count = 0;

        FakeClock clock;
        auto factory = make_ws_factory();
        DuctaEngine<> engine{clock, factory};
        ASSERT_TRUE(configure(engine, pipeline(R"({ "host": "127.0.0.1", "port": )" +
                                               std::to_string(port) + R"(, "retry_frames": 1 })")));
        int requests = 0;
        Peer peer;
        bool active = false;
        Driver driver{[&](int) {
            if (!active)
            {
                auto accepted = server.accept(peer.socket);
                active = accepted && *accepted;
                peer.rx.clear();
            }
            if (active)
            {
                bool const open = peer.pump();
                std::string head;
                if (peer.take_head(head))
                {
                    ++requests;
                    std::string const key = header_value(head, "Sec-WebSocket-Key");
                    P::WSKeyText const accept = P::ws_accept_key(ducta::StringView{key.data(), key.size()});
                    bool const no_connection = c.extra == "@no-connection";
                    peer.write(bytes_of(c.status + "\r\nUpgrade: websocket\r\n" +
                                        (no_connection ? "" : "Connection: Upgrade\r\n") +
                                        "Sec-WebSocket-Accept: " + std::string(accept.data(), accept.size()) +
                                        "\r\n" + (no_connection ? "" : c.extra) + "\r\n"));
                    peer.send_frame(P::WSOpcode::Binary, {1}, false);
                }
                if (!open)
                {
                    peer.socket.close();
                    active = false;
                }
            }
            return requests >= 2;
        }};
        EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
        EXPECT_GE(requests, 2) << c.status << " " << c.extra;
        EXPECT_TRUE(sink_items.empty()) << c.status << " " << c.extra;
    }
}

TEST_F(WebSocketNodes, client_masks_differ)
{
    TCPSocket server;
    ASSERT_TRUE(server.listen(loopback(0)));
    uint16_t const port = server.local_address()->port();
    source_count = 100000;

    FakeClock clock;
    auto factory = make_ws_factory();
    DuctaEngine<> engine{clock, factory};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "host": "127.0.0.1", "port": )" +
                                           std::to_string(port) + " }")));
    Peer peer;
    int phase = 0;
    std::vector<Bytes> masks;
    Driver driver{[&](int) {
        if (phase == 0)
        {
            auto accepted = server.accept(peer.socket);
            phase = accepted && *accepted ? 1 : 0;
        }
        if (phase >= 1)
        {
            peer.pump();
        }
        std::string head;
        if (phase == 1 && peer.take_head(head))
        {
            std::string const key = header_value(head, "Sec-WebSocket-Key");
            EXPECT_TRUE(P::ws_key_valid(ducta::StringView{key.data(), key.size()}));
            P::WSKeyText const accept = P::ws_accept_key(ducta::StringView{key.data(), key.size()});
            peer.write(bytes_of("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                "Sec-WebSocket-Accept: " +
                                std::string(accept.data(), accept.size()) + "\r\n\r\n"));
            phase = 2;
        }
        while (phase == 2 && peer.rx.size() >= 6)
        {
            P::WSFrameHeader header;
            if (P::ws_parse_header(Span<uint8_t const>{peer.rx.data(), peer.rx.size()}, header) !=
                    P::WSParse::Complete ||
                peer.rx.size() < header.header_size + header.payload_size)
            {
                break;
            }
            masks.emplace_back(header.mask, header.mask + 4);
            peer.rx.erase(peer.rx.begin(),
                          peer.rx.begin() + static_cast<long>(header.header_size + header.payload_size));
        }
        return masks.size() >= 50;
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
    ASSERT_GE(masks.size(), 50u);
    std::sort(masks.begin(), masks.end());
    EXPECT_GE(std::unique(masks.begin(), masks.end()) - masks.begin(), 48); // random 32-bit masks
}

#endif // DUCTA_NETWORK_WEBSOCKET
