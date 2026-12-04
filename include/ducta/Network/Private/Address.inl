/**
 * @file Address.inl
 * @brief Implementation of Address
 */

#ifndef DUCTA_NETWORK_ADDRESS_INL
#define DUCTA_NETWORK_ADDRESS_INL

#include "ducta/Network/Address.hpp"

#include "ducta/Core/Algorithms/Format.hpp"
#include "ducta/Network/Private/Backend.hpp"
#include "ducta/Network/Private/Error.hpp"

namespace ducta {
namespace Network {

namespace Private {

/* Longest host name (RFC 1035) plus the terminating NUL */
constexpr size_t kMaxHostLength = 254;

/* Parse "a.b.c.d" (decimal, 0..255, no sign, at most 3 digits a part) */
inline bool parse_ipv4(StringView text, Address::Octets& octets) noexcept
{
    size_t part = 0;
    size_t digits = 0;
    unsigned value = 0;
    for (char const c : text)
    {
        if (c >= '0' && c <= '9')
        {
            if (++digits > 3)
            {
                return false;
            }
            value = value * 10u + static_cast<unsigned>(c - '0');
        }
        else if (c == '.' && digits != 0 && part < 3)
        {
            if (value > 255u)
            {
                return false;
            }
            octets[part++] = static_cast<uint8_t>(value);
            digits = 0;
            value = 0;
        }
        else
        {
            return false;
        }
    }

    if (part != 3 || digits == 0 || value > 255u)
    {
        return false;
    }
    octets[3] = static_cast<uint8_t>(value);
    return true;
}

} // namespace Private

inline Address::Address(Octets const& octets, uint16_t port) noexcept
    : m_octets(octets)
    , m_port(port)
    , m_valid(true)
{
}

inline Address Address::any(uint16_t port) noexcept
{
    return Address{Octets{}, port};
}

inline Expected<Address, Error> Address::resolve(StringView host, uint16_t port)
{
    if (host.empty())
    {
        return Unexpected<Error>{Private::make_error("resolve: the host is empty")};
    }

    Octets octets{};
    if (Private::parse_ipv4(host, octets))
    {
        return Address{octets, port};
    }

    if (host.size() >= Private::kMaxHostLength)
    {
        return Unexpected<Error>{Private::make_error("resolve: the host name is too long")};
    }

    char name[Private::kMaxHostLength] = {};
    for (size_t i = 0; i < host.size(); ++i)
    {
        name[i] = host[i];
    }

    auto resolved = Private::resolve_host(name);
    if (!resolved)
    {
        return Unexpected<Error>{resolved.error()};
    }
    return Address{*resolved, port};
}

inline Address::Text Address::to_string() const
{
    Text text;
    if (m_valid)
    {
        format_to(text, "{}.{}.{}.{}:{}", unsigned{m_octets[0]}, unsigned{m_octets[1]}, unsigned{m_octets[2]},
                  unsigned{m_octets[3]}, unsigned{m_port});
    }
    return text;
}

} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_ADDRESS_INL
