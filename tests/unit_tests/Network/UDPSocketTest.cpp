#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "ducta/Network/UDPSocket.hpp"

using namespace ducta;
using namespace ducta::Network;

namespace {

Address loopback(uint16_t port = 0)
{
    return *Address::resolve("127.0.0.1", port);
}

/* Bind the socket to a free loopback port */
void bind_loopback(UDPSocket& socket)
{
    auto bound = socket.bind(loopback());
    ASSERT_TRUE(bound) << std::string(bound.error().message.data(), bound.error().message.size());
}

constexpr Chrono::TimestampUS kWait{1000000};

} // namespace

TEST(UDPSocketTest, new_socket_is_not_open)
{
    UDPSocket socket;
    EXPECT_FALSE(socket.is_open());
    EXPECT_FALSE(socket.local_address());
}

TEST(UDPSocketTest, bind_to_port_zero_gets_a_free_port)
{
    UDPSocket socket;
    bind_loopback(socket);
    ASSERT_TRUE(socket.is_open());
    auto local = socket.local_address();
    ASSERT_TRUE(local);
    EXPECT_NE(local->port(), 0);
}

TEST(UDPSocketTest, datagram_arrives_unchanged)
{
    UDPSocket receiver;
    bind_loopback(receiver);
    Address const destination = *receiver.local_address();

    UDPSocket sender;
    ASSERT_TRUE(sender.open());
    std::vector<uint8_t> const data{0x00, 0x01, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF};
    auto sent = sender.send_to(Span<uint8_t const>{data.data(), data.size()}, destination);
    ASSERT_TRUE(sent);
    EXPECT_EQ(*sent, data.size());

    std::vector<uint8_t> buffer(64);
    Address from;
    auto received = receiver.receive_from(Span<uint8_t>{buffer.data(), buffer.size()}, from, kWait);
    ASSERT_TRUE(received);
    ASSERT_TRUE(*received);
    buffer.resize(**received);
    EXPECT_EQ(buffer, data);
    EXPECT_EQ(from.port(), sender.local_address()->port());
}

TEST(UDPSocketTest, receive_without_data_times_out)
{
    UDPSocket receiver;
    bind_loopback(receiver);
    uint8_t buffer[8];
    Address from;
    auto received = receiver.receive_from(Span<uint8_t>{buffer, sizeof(buffer)}, from, Chrono::TimestampUS{1000});
    ASSERT_TRUE(received);
    EXPECT_FALSE(*received);
}

TEST(UDPSocketTest, functions_of_a_closed_socket_return_errors)
{
    UDPSocket socket;
    uint8_t buffer[4] = {};
    Address from;
    EXPECT_FALSE(socket.send_to(Span<uint8_t const>{buffer, sizeof(buffer)}, loopback(9)));
    EXPECT_FALSE(socket.receive_from(Span<uint8_t>{buffer, sizeof(buffer)}, from, Chrono::TimestampUS{0}));
}

TEST(UDPSocketTest, bind_to_a_used_port_is_an_error)
{
    UDPSocket first;
    bind_loopback(first);
    UDPSocket second;
    auto bound = second.bind(*first.local_address());
    ASSERT_FALSE(bound);
    EXPECT_EQ(std::string(bound.error().message.data(), 4), "bind");
}

TEST(UDPSocketTest, close_and_open_again)
{
    UDPSocket socket;
    bind_loopback(socket);
    socket.close();
    EXPECT_FALSE(socket.is_open());
    ASSERT_TRUE(socket.open());
    EXPECT_TRUE(socket.is_open());
}

TEST(UDPSocketTest, sender_address_is_given)
{
    UDPSocket receiver;
    bind_loopback(receiver);
    UDPSocket sender;
    bind_loopback(sender);

    uint8_t const byte = 7;
    ASSERT_TRUE(sender.send_to(Span<uint8_t const>{&byte, 1}, *receiver.local_address()));

    uint8_t buffer[4] = {};
    Address from;
    auto received = receiver.receive_from(Span<uint8_t>{buffer, sizeof(buffer)}, from, kWait);
    ASSERT_TRUE(received);
    ASSERT_TRUE(*received);
    EXPECT_EQ(from, *sender.local_address());
}
