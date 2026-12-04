#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "ducta/Network/TCPSocket.hpp"

using namespace ducta;
using namespace ducta::Network;

namespace {

using Bytes = std::vector<uint8_t>;

Address loopback(uint16_t port = 0)
{
    return *Address::resolve("127.0.0.1", port);
}

std::string text_of(Error const& error)
{
    return std::string(error.message.data(), error.message.size());
}

constexpr Chrono::TimestampUS kWait{1000000};

void wait_a_little()
{
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

/* A connected pair: the server side is `accepted`, the client side is `client` */
void connect_pair(TCPSocket& listener, TCPSocket& client, TCPSocket& accepted)
{
    auto listening = listener.listen(loopback());
    ASSERT_TRUE(listening) << text_of(listening.error());
    auto const port = listener.local_address()->port();

    auto started = client.connect(loopback(port));
    ASSERT_TRUE(started) << text_of(started.error());

    for (int attempt = 0; attempt < 2000 && !accepted.is_open(); ++attempt)
    {
        auto taken = listener.accept(accepted);
        ASSERT_TRUE(taken) << text_of(taken.error());
        if (!*taken)
        {
            wait_a_little();
        }
    }
    ASSERT_TRUE(accepted.is_open());

    for (int attempt = 0; attempt < 2000; ++attempt)
    {
        auto done = client.finish_connect();
        ASSERT_TRUE(done) << text_of(done.error());
        if (*done)
        {
            return;
        }
        wait_a_little();
    }
    FAIL() << "the connection did not finish";
}

} // namespace

TEST(TCPSocketTest, new_socket_is_not_open)
{
    TCPSocket socket;
    EXPECT_FALSE(socket.is_open());
    EXPECT_FALSE(socket.local_address());
    EXPECT_FALSE(socket.send(Span<uint8_t const>{}));
    EXPECT_FALSE(socket.accept(socket));
}

TEST(TCPSocketTest, listen_on_port_zero_gets_a_free_port)
{
    TCPSocket listener;
    ASSERT_TRUE(listener.listen(loopback()));
    ASSERT_TRUE(listener.local_address());
    EXPECT_NE(listener.local_address()->port(), 0);
}

TEST(TCPSocketTest, accept_without_a_client_gives_false)
{
    TCPSocket listener;
    TCPSocket client;
    ASSERT_TRUE(listener.listen(loopback()));
    auto taken = listener.accept(client);
    ASSERT_TRUE(taken);
    EXPECT_FALSE(*taken);
    EXPECT_FALSE(client.is_open());
}

TEST(TCPSocketTest, bytes_go_both_ways)
{
    TCPSocket listener;
    TCPSocket client;
    TCPSocket accepted;
    connect_pair(listener, client, accepted);

    Bytes const request{1, 2, 3, 4};
    auto sent = client.send(Span<uint8_t const>{request.data(), request.size()});
    ASSERT_TRUE(sent);
    EXPECT_EQ(*sent, request.size());

    Bytes buffer(16);
    auto received = accepted.receive(Span<uint8_t>{buffer.data(), buffer.size()}, kWait);
    ASSERT_TRUE(received);
    ASSERT_TRUE(*received);
    buffer.resize(**received);
    EXPECT_EQ(buffer, request);

    Bytes const answer{9};
    ASSERT_TRUE(accepted.send(Span<uint8_t const>{answer.data(), answer.size()}));
    buffer.assign(16, 0);
    received = client.receive(Span<uint8_t>{buffer.data(), buffer.size()}, kWait);
    ASSERT_TRUE(received);
    ASSERT_TRUE(*received);
    EXPECT_EQ(**received, 1u);
    EXPECT_EQ(buffer[0], 9);
}

TEST(TCPSocketTest, receive_without_bytes_gives_no_value)
{
    TCPSocket listener;
    TCPSocket client;
    TCPSocket accepted;
    connect_pair(listener, client, accepted);

    Bytes buffer(16);
    auto received = client.receive(Span<uint8_t>{buffer.data(), buffer.size()}, Chrono::TimestampUS{0});
    ASSERT_TRUE(received);
    EXPECT_FALSE(*received);
}

TEST(TCPSocketTest, closed_connection_gives_zero_bytes)
{
    TCPSocket listener;
    TCPSocket client;
    TCPSocket accepted;
    connect_pair(listener, client, accepted);

    accepted.close();
    Bytes buffer(16);
    auto received = client.receive(Span<uint8_t>{buffer.data(), buffer.size()}, kWait);
    ASSERT_TRUE(received);
    ASSERT_TRUE(*received);
    EXPECT_EQ(**received, 0u);
}

TEST(TCPSocketTest, connect_to_a_port_without_a_server_fails)
{
    TCPSocket listener;
    ASSERT_TRUE(listener.listen(loopback()));
    auto const port = listener.local_address()->port();
    listener.close();

    TCPSocket client;
    auto started = client.connect(loopback(port));
    bool failed = !started;
    for (int attempt = 0; started && !failed && attempt < 2000; ++attempt)
    {
        auto done = client.finish_connect();
        failed = !done;
        if (done && *done)
        {
            break;
        }
        wait_a_little();
    }
    EXPECT_TRUE(failed);
}

TEST(TCPSocketTest, invalid_address_is_an_error)
{
    TCPSocket socket;
    EXPECT_FALSE(socket.connect(Address{}));
    EXPECT_FALSE(socket.listen(Address{}));
}
