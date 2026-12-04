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
#include "ducta/Network/Private/WebSocket/Frame.hpp"
#include "ducta/Network/Private/WebSocket/Handshake.hpp"
#include "ducta/Network/Private/WebSocket/Sha1.hpp"
#include "ducta/Network/Receiver.hpp"
#include "ducta/Network/Sender.hpp"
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
        if (frame <= source_count)
        {
            buffer[1] = frame;
            bytes.set(Span<uint8_t const>{buffer, sizeof(buffer)});
        }
    }
    void release()
    {
    }
};

/* All items that came */
inline std::vector<Bytes> sink_items;

struct ListSink
{
    IO::TInput<Receiver::Received const&> items;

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

    void send_frame(P::WSOpcode opcode, Bytes const& payload, bool masked, bool fin = true)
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
        write(frame);
    }
};

std::string header_value(std::string const& head, std::string const& name)
{
    ducta::StringView const value = P::http_header(ducta::StringView{head.data(), head.size()},
                                               ducta::StringView{name.data(), name.size()});
    return std::string(value.data(), value.size());
}

} // namespace WSTest

DEFINE_NODE_OUTPUTS(WSTest::ByteSource, ("bytes", bytes));
DEFINE_NODE_INPUTS(WSTest::ListSink, ("items", items));
DECLARE_NODE(WsSource, WSTest::ByteSource);
DECLARE_NODE(WsSink, WSTest::ListSink);
DECLARE_NODE(WsReceiver, ducta::Network::Receiver);
DECLARE_NODE(WsSender, ducta::Network::Sender);

namespace {

using namespace WSTest;

/* in (Receiver) -> sink; source -> out (Sender) over in.link */
std::string pipeline(std::string const& receiver, std::string const& sender = "{}")
{
    return R"({ "nodes": { "source": { "type": "WsSource" }, "sink": { "type": "WsSink" },
      "in": { "type": "WsReceiver", "config": )" +
           receiver + R"( }, "out": { "type": "WsSender", "config": )" + sender + R"( } },
      "pipeline": { "order": ["in", "source", "sink", "out"],
        "connections": [ { "in.received": "sink.items" }, { "source.bytes": "out.send" },
                         { "in.link": "out.link" } ] } })";
}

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
    EXPECT_TRUE(socket.listen(loopback(0)));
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
        P::Sha1 sha1;
        sha1.update(Span<uint8_t const>{reinterpret_cast<uint8_t const*>(text.data()), text.size()});
        P::Sha1::Digest const digest = sha1.finish();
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

// ---------- Server ----------

TEST_F(WebSocketNodes, server_handshake_messages_fragments_ping_and_close)
{
    uint16_t const port = free_tcp_port();
    source_count = 100000;

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "protocol": "ws", "local_port": )" + std::to_string(port) +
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
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "protocol": "ws", "local_port": )" + std::to_string(port) + " }",
                                           R"({ "format": "text" })")));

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
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "protocol": "ws", "local_port": )" + std::to_string(port) + " }")));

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
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "protocol": "ws", "local_port": )" + std::to_string(port) + " }")));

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
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "protocol": "ws", "local_port": )" + std::to_string(port) + " }")));

    Bytes large(200000);
    for (size_t i = 0; i < large.size(); ++i)
    {
        large[i] = static_cast<uint8_t>(i * 7);
    }

    Peer peer;
    Connector connector{peer, port};
    std::string head;
    int phase = 0;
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
            std::thread([&peer, &large]() { peer.send_frame(P::WSOpcode::Binary, large, true); }).detach();
            phase = 2;
        }
        return !sink_items.empty();
    }};
    EXPECT_EQ(engine.run(driver), EXIT_SUCCESS);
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
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "protocol": "ws", "host": "127.0.0.1", "port": )" +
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
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, pipeline(R"({ "protocol": "ws", "host": "127.0.0.1", "port": )" +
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

    /* One pipeline: a server (in) and a client (client_in, client_out) */
    std::string const json = R"({ "nodes": { "source": { "type": "WsSource" }, "sink": { "type": "WsSink" },
      "in": { "type": "WsReceiver", "config": { "protocol": "ws", "local_port": )" +
                             std::to_string(port) + R"( } },
      "client_in": { "type": "WsReceiver", "config": { "protocol": "ws", "host": "127.0.0.1", "port": )" +
                             std::to_string(port) + R"(, "retry_frames": 1 } },
      "client_out": { "type": "WsSender" } },
      "pipeline": { "order": ["in", "client_in", "source", "sink", "client_out"],
        "connections": [ { "in.received": "sink.items" }, { "source.bytes": "client_out.send" },
                         { "client_in.link": "client_out.link" } ] } })";

    FakeClock clock;
    DuctaEngine<> engine{clock};
    ASSERT_TRUE(configure(engine, json));
    EXPECT_EQ(engine.run(Driver{[](int) { return sink_items.size() >= 3; }}), EXIT_SUCCESS);

    ASSERT_GE(sink_items.size(), 3u);
    for (Bytes const& item : sink_items)
    {
        ASSERT_EQ(item.size(), 2u);
        EXPECT_EQ(item[0], 0xCD);
    }
}
