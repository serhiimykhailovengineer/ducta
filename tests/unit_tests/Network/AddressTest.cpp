#include <gtest/gtest.h>

#include <string>

#include "ducta/Network/Address.hpp"

using namespace ducta;
using namespace ducta::Network;

namespace {

std::string text(Address const& address)
{
    auto const value = address.to_string();
    return std::string(value.data(), value.size());
}

std::string error_text(Expected<Address, Error> const& result)
{
    return std::string(result.error().message.data(), result.error().message.size());
}

} // namespace

TEST(AddressTest, default_address_is_not_valid)
{
    Address address;
    EXPECT_FALSE(address.valid());
    EXPECT_EQ(text(address), "");
}

TEST(AddressTest, address_from_octets)
{
    Address const address{Address::Octets{192, 168, 1, 20}, 9000};
    EXPECT_TRUE(address.valid());
    EXPECT_EQ(address.port(), 9000);
    EXPECT_EQ(address.octets()[3], 20);
    EXPECT_EQ(text(address), "192.168.1.20:9000");
}

TEST(AddressTest, any_is_zero)
{
    EXPECT_EQ(text(Address::any(8765)), "0.0.0.0:8765");
}

TEST(AddressTest, resolves_a_numeric_address)
{
    auto address = Address::resolve("127.0.0.1", 9000);
    ASSERT_TRUE(address);
    EXPECT_EQ(*address, (Address{Address::Octets{127, 0, 0, 1}, 9000}));

    auto broadcast = Address::resolve("255.255.255.255", 65535);
    ASSERT_TRUE(broadcast);
    EXPECT_EQ(text(*broadcast), "255.255.255.255:65535");
}

TEST(AddressTest, resolves_localhost)
{
    auto address = Address::resolve("localhost", 1);
    ASSERT_TRUE(address) << error_text(address);
    EXPECT_EQ(address->octets()[0], 127);
}

TEST(AddressTest, empty_host_is_an_error)
{
    auto address = Address::resolve("", 9000);
    ASSERT_FALSE(address);
    EXPECT_NE(error_text(address).find("empty"), std::string::npos);
}

TEST(AddressTest, too_long_host_is_an_error)
{
    std::string const host(300, 'a');
    EXPECT_FALSE(Address::resolve(StringView{host.data(), host.size()}, 9000));
}

TEST(AddressTest, numeric_addresses_are_parsed_strictly)
{
    Address::Octets octets{};
    EXPECT_TRUE(Network::Private::parse_ipv4("0.0.0.0", octets));
    EXPECT_TRUE(Network::Private::parse_ipv4("10.20.30.40", octets));
    EXPECT_EQ(octets, (Address::Octets{10, 20, 30, 40}));

    /* Not numeric: resolve() gives them to the system resolver */
    for (char const* text : {"", "256.1.1.1", "1.2.3", "1.2.3.4.5", "1..2.3", "1.2.3.", ".1.2.3", "0001.2.3.4", "a.b.c.d",
                             "1.2.3.4 "})
    {
        EXPECT_FALSE(Network::Private::parse_ipv4(text, octets)) << text;
    }
}

TEST(AddressTest, comparison)
{
    Address const a{Address::Octets{10, 0, 0, 1}, 1};
    EXPECT_EQ(a, (Address{Address::Octets{10, 0, 0, 1}, 1}));
    EXPECT_NE(a, (Address{Address::Octets{10, 0, 0, 1}, 2}));
    EXPECT_NE(a, Address{});
}
