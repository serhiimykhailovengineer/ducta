/**
 * @file Address.hpp
 * @brief IPv4 address and port of a network endpoint
 *
 *     auto address = Address::resolve("192.168.1.20", 9000);
 *     if (!address) { ... address.error().message ... }
 *
 * The address does not depend on the platform: the socket backends (BSD sockets, Winsock,
 * Arduino WiFi) change it to their own type.
 */

#ifndef DUCTA_NETWORK_ADDRESS_HPP
#define DUCTA_NETWORK_ADDRESS_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Array.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/Core/Types/StringView.hpp"

namespace ducta {
namespace Network {

class Address
{
public:
    using Octets = Array<uint8_t, 4>;

    /* Text of an address, e.g. "192.168.1.20:9000" */
    using Text = String<24>;

public:
    /* An address that is not valid */
    Address() = default;

    Address(Octets const& octets, uint16_t port) noexcept;

    /* 0.0.0.0: all local interfaces (use it with bind) */
    static Address any(uint16_t port) noexcept;

    /*
     * @brief Get the address of a numeric address or a host name
     * @param host Numeric address ("192.168.1.20") or host name ("localhost").
     *             A numeric address does not use the network.
     * @param port Port number
     */
    static Expected<Address, Error> resolve(StringView host, uint16_t port);

    bool valid() const noexcept
    {
        return m_valid;
    }

    Octets const& octets() const noexcept
    {
        return m_octets;
    }

    uint16_t port() const noexcept
    {
        return m_port;
    }

    /* Text of the address; empty if the address is not valid */
    Text to_string() const;

    friend bool operator==(Address const& a, Address const& b) noexcept
    {
        return a.m_valid == b.m_valid && a.m_octets == b.m_octets && a.m_port == b.m_port;
    }

    friend bool operator!=(Address const& a, Address const& b) noexcept
    {
        return !(a == b);
    }

private:
    Octets m_octets{};
    uint16_t m_port = 0;
    bool m_valid = false;
};

} // namespace Network
} // namespace ducta

#include "ducta/Network/Private/Address.inl"

#endif // DUCTA_NETWORK_ADDRESS_HPP
