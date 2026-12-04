/**
 * @file Sha1.hpp
 * @brief Private SHA-1 (FIPS 180-4) and Base64 (RFC 4648) for the WebSocket handshake
 *
 * The handshake uses SHA-1 only to show that the server read the request (RFC 6455, 4.2.2);
 * it is not used for security.
 */

#ifndef DUCTA_NETWORK_PRIVATE_WEBSOCKET_SHA1_HPP
#define DUCTA_NETWORK_PRIVATE_WEBSOCKET_SHA1_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Array.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"

namespace ducta {
namespace Network {
namespace Private {

class SHA1
{
public:
    using Digest = Array<uint8_t, 20>;

    void update(Span<uint8_t const> bytes) noexcept
    {
        for (uint8_t const byte : bytes)
        {
            m_block[m_block_size++] = byte;
            if (m_block_size == 64)
            {
                process();
                m_block_size = 0;
            }
        }
        m_length += bytes.size();
    }

    Digest finish() noexcept
    {
        uint64_t const bits = m_length * 8u;
        m_block[m_block_size++] = 0x80;
        if (m_block_size > 56)
        {
            while (m_block_size < 64)
            {
                m_block[m_block_size++] = 0;
            }
            process();
            m_block_size = 0;
        }
        while (m_block_size < 56)
        {
            m_block[m_block_size++] = 0;
        }
        for (int i = 7; i >= 0; --i)
        {
            m_block[m_block_size++] = static_cast<uint8_t>(bits >> (8 * i));
        }
        process();

        Digest digest{};
        for (size_t i = 0; i < 5; ++i)
        {
            digest[4 * i + 0] = static_cast<uint8_t>(m_state[i] >> 24);
            digest[4 * i + 1] = static_cast<uint8_t>(m_state[i] >> 16);
            digest[4 * i + 2] = static_cast<uint8_t>(m_state[i] >> 8);
            digest[4 * i + 3] = static_cast<uint8_t>(m_state[i]);
        }
        return digest;
    }

private:
    static uint32_t rotate(uint32_t value, unsigned bits) noexcept
    {
        return (value << bits) | (value >> (32u - bits));
    }

    void process() noexcept
    {
        uint32_t words[80];
        for (size_t i = 0; i < 16; ++i)
        {
            words[i] = (static_cast<uint32_t>(m_block[4 * i]) << 24) | (static_cast<uint32_t>(m_block[4 * i + 1]) << 16) |
                       (static_cast<uint32_t>(m_block[4 * i + 2]) << 8) | static_cast<uint32_t>(m_block[4 * i + 3]);
        }
        for (size_t i = 16; i < 80; ++i)
        {
            words[i] = rotate(words[i - 3] ^ words[i - 8] ^ words[i - 14] ^ words[i - 16], 1);
        }

        uint32_t a = m_state[0];
        uint32_t b = m_state[1];
        uint32_t c = m_state[2];
        uint32_t d = m_state[3];
        uint32_t e = m_state[4];
        for (size_t i = 0; i < 80; ++i)
        {
            uint32_t f = 0;
            uint32_t k = 0;
            if (i < 20)
            {
                f = (b & c) | (~b & d);
                k = 0x5A827999u;
            }
            else if (i < 40)
            {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            }
            else if (i < 60)
            {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            }
            else
            {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }
            uint32_t const next = rotate(a, 5) + f + e + k + words[i];
            e = d;
            d = c;
            c = rotate(b, 30);
            b = a;
            a = next;
        }
        m_state[0] += a;
        m_state[1] += b;
        m_state[2] += c;
        m_state[3] += d;
        m_state[4] += e;
    }

private:
    uint32_t m_state[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    uint8_t m_block[64] = {};
    size_t m_block_size = 0;
    uint64_t m_length = 0;
};

/* Base64 (RFC 4648) of bytes; out must have room for 4 * ((size + 2) / 3) characters */
inline size_t base64_encode(Span<uint8_t const> bytes, char* out) noexcept
{
    static char const alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t written = 0;
    size_t i = 0;
    for (; i + 2 < bytes.size(); i += 3)
    {
        uint32_t const group = (uint32_t{bytes[i]} << 16) | (uint32_t{bytes[i + 1]} << 8) | bytes[i + 2];
        out[written++] = alphabet[(group >> 18) & 63u];
        out[written++] = alphabet[(group >> 12) & 63u];
        out[written++] = alphabet[(group >> 6) & 63u];
        out[written++] = alphabet[group & 63u];
    }
    if (i < bytes.size())
    {
        uint32_t group = uint32_t{bytes[i]} << 16;
        if (i + 1 < bytes.size())
        {
            group |= uint32_t{bytes[i + 1]} << 8;
        }
        out[written++] = alphabet[(group >> 18) & 63u];
        out[written++] = alphabet[(group >> 12) & 63u];
        out[written++] = i + 1 < bytes.size() ? alphabet[(group >> 6) & 63u] : '=';
        out[written++] = '=';
    }
    return written;
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_WEBSOCKET_SHA1_HPP
