/**
 * @file UTF8.hpp
 * @brief Private UTF-8 check (RFC 3629) of WebSocket text messages and close reasons
 */

#ifndef DUCTA_NETWORK_PRIVATE_WEBSOCKET_UTF8_HPP
#define DUCTA_NETWORK_PRIVATE_WEBSOCKET_UTF8_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Integers.hpp"

namespace ducta {
namespace Network {
namespace Private {

/* true if the bytes are valid UTF-8: no overlong forms, no surrogates, at most U+10FFFF */
inline bool utf8_valid(uint8_t const* bytes, size_t size) noexcept
{
    size_t i = 0;
    while (i < size)
    {
        uint8_t const first = bytes[i];
        if (first < 0x80)
        {
            ++i;
            continue;
        }

        size_t length = 0;
        uint8_t low = 0x80;
        uint8_t high = 0xBF;
        if (first >= 0xC2 && first <= 0xDF)
        {
            length = 2;
        }
        else if (first == 0xE0)
        {
            length = 3;
            low = 0xA0;
        }
        else if ((first >= 0xE1 && first <= 0xEC) || first == 0xEE || first == 0xEF)
        {
            length = 3;
        }
        else if (first == 0xED)
        {
            length = 3;
            high = 0x9F; // no surrogates
        }
        else if (first == 0xF0)
        {
            length = 4;
            low = 0x90;
        }
        else if (first >= 0xF1 && first <= 0xF3)
        {
            length = 4;
        }
        else if (first == 0xF4)
        {
            length = 4;
            high = 0x8F;
        }
        else
        {
            return false;
        }

        if (size - i < length)
        {
            return false;
        }
        if (bytes[i + 1] < low || bytes[i + 1] > high)
        {
            return false;
        }
        for (size_t k = 2; k < length; ++k)
        {
            if (bytes[i + k] < 0x80 || bytes[i + k] > 0xBF)
            {
                return false;
            }
        }
        i += length;
    }
    return true;
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_WEBSOCKET_UTF8_HPP
