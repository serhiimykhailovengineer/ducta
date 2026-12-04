/**
 * @file Handshake.hpp
 * @brief Private parts of the WebSocket opening handshake (RFC 6455, section 4)
 */

#ifndef DUCTA_NETWORK_PRIVATE_WEBSOCKET_HANDSHAKE_HPP
#define DUCTA_NETWORK_PRIVATE_WEBSOCKET_HANDSHAKE_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Array.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/StringView.hpp"

#include "ducta/Network/Private/WebSocket/SHA1.hpp"

namespace ducta {
namespace Network {
namespace Private {

/* A Sec-WebSocket-Key (16 bytes) or Sec-WebSocket-Accept (20 bytes) in Base64 */
using WSKeyText = Array<char, 28>;

inline StringView text_of(WSKeyText const& key) noexcept
{
    return StringView{key.data(), key.size()};
}

/* Sec-WebSocket-Accept of a Sec-WebSocket-Key */
inline WSKeyText ws_accept_key(StringView key) noexcept
{
    static char const guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    SHA1 sha1;
    sha1.update(Span<uint8_t const>{reinterpret_cast<uint8_t const*>(key.data()), key.size()});
    sha1.update(Span<uint8_t const>{reinterpret_cast<uint8_t const*>(guid), sizeof(guid) - 1});
    SHA1::Digest const digest = sha1.finish();

    WSKeyText text{};
    base64_encode(Span<uint8_t const>{digest.data(), digest.size()}, text.data());
    return text;
}

/* Sec-WebSocket-Key of 16 random bytes (24 characters; the rest of the text is zero) */
inline WSKeyText ws_client_key(uint8_t const (&random)[16]) noexcept
{
    WSKeyText text{};
    char encoded[24];
    base64_encode(Span<uint8_t const>{random, 16}, encoded);
    for (size_t i = 0; i < 24; ++i)
    {
        text[i] = encoded[i];
    }
    for (size_t i = 24; i < text.size(); ++i)
    {
        text[i] = 0;
    }
    return text;
}

/* true if the key is Base64 of exactly 16 bytes (RFC 6455, 4.1) */
inline bool ws_key_valid(StringView key) noexcept
{
    if (key.size() != 24 || key[22] != '=' || key[23] != '=')
    {
        return false;
    }
    auto is_base64 = [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/';
    };
    for (size_t i = 0; i < 22; ++i)
    {
        if (!is_base64(key[i]))
        {
            return false;
        }
    }
    /* The last character carries 2 bits of data: its 4 low bits must be zero */
    static char const ending[] = "AQgw";
    for (char const c : StringView{ending})
    {
        if (key[21] == c)
        {
            return true;
        }
    }
    return false;
}

inline char ascii_lower(char c) noexcept
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

inline bool equal_no_case(StringView a, StringView b) noexcept
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (ascii_lower(a[i]) != ascii_lower(b[i]))
        {
            return false;
        }
    }
    return true;
}

inline StringView trim(StringView text) noexcept
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t'))
    {
        ++begin;
    }
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t'))
    {
        --end;
    }
    return text.substr(begin, end - begin);
}

/* End of the HTTP head ("\r\n\r\n" included); 0 if the head is not complete */
inline size_t http_head_size(Span<uint8_t const> bytes) noexcept
{
    for (size_t i = 3; i < bytes.size(); ++i)
    {
        if (bytes[i - 3] == '\r' && bytes[i - 2] == '\n' && bytes[i - 1] == '\r' && bytes[i] == '\n')
        {
            return i + 1;
        }
    }
    return 0;
}

/* The first line of an HTTP head */
inline StringView http_first_line(StringView head) noexcept
{
    size_t const end = head.find("\r\n");
    return end == StringView::npos ? head : head.substr(0, end);
}

/* Value of a header (name without case); empty if there is no such header */
inline StringView http_header(StringView head, StringView name) noexcept
{
    size_t position = head.find("\r\n");
    while (position != StringView::npos)
    {
        position += 2;
        size_t const end = head.find("\r\n", position);
        if (end == StringView::npos || end == position)
        {
            return {};
        }
        StringView const line = head.substr(position, end - position);
        size_t const colon = line.find(':');
        if (colon != StringView::npos && equal_no_case(trim(line.substr(0, colon)), name))
        {
            return trim(line.substr(colon + 1));
        }
        position = end;
    }
    return {};
}

/*
 * @brief true if a comma-separated list (header value) has the token
 * @param exact true: the case must be the same (subprotocols); false: case is ignored (Upgrade,
 *        Connection)
 */
inline bool http_list_has(StringView list, StringView token, bool exact = false) noexcept
{
    while (!list.empty())
    {
        size_t const comma = list.find(',');
        StringView const item = trim(comma == StringView::npos ? list : list.substr(0, comma));
        if (exact ? item == token : equal_no_case(item, token))
        {
            return true;
        }
        if (comma == StringView::npos)
        {
            return false;
        }
        list = list.substr(comma + 1);
    }
    return false;
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_WEBSOCKET_HANDSHAKE_HPP
