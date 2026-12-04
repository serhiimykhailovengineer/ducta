/**
 * @file Frame.hpp
 * @brief Private WebSocket frame header (RFC 6455, section 5.2)
 */

#ifndef DUCTA_NETWORK_PRIVATE_WEBSOCKET_FRAME_HPP
#define DUCTA_NETWORK_PRIVATE_WEBSOCKET_FRAME_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"

namespace ducta {
namespace Network {
namespace Private {

enum class WSOpcode : uint8_t
{
    Continuation = 0x0,
    Text = 0x1,
    Binary = 0x2,
    Close = 0x8,
    Ping = 0x9,
    Pong = 0xA
};

/* Longest frame header: 2 + 8 (length) + 4 (mask) */
constexpr size_t kWSMaxHeaderBytes = 14;

struct WSFrameHeader
{
    bool fin = false;
    uint8_t opcode = 0;
    bool masked = false;
    uint8_t mask[4] = {0, 0, 0, 0};
    uint64_t payload_size = 0;
    size_t header_size = 0;
};

enum class WSParse
{
    Incomplete, // more bytes are necessary
    Complete,
    Invalid // reserved bits set, or a length that is not allowed or not in its shortest form
};

inline WSParse ws_parse_header(Span<uint8_t const> bytes, WSFrameHeader& header) noexcept
{
    if (bytes.size() < 2)
    {
        return WSParse::Incomplete;
    }

    header.fin = (bytes[0] & 0x80u) != 0;
    if ((bytes[0] & 0x70u) != 0)
    {
        return WSParse::Invalid; // no extension is agreed
    }
    header.opcode = bytes[0] & 0x0Fu;
    header.masked = (bytes[1] & 0x80u) != 0;

    size_t position = 2;
    uint64_t size = bytes[1] & 0x7Fu;
    if (size == 126)
    {
        if (bytes.size() < 4)
        {
            return WSParse::Incomplete;
        }
        size = (uint64_t{bytes[2]} << 8) | bytes[3];
        if (size < 126)
        {
            return WSParse::Invalid; // not the shortest form (RFC 6455, 5.2)
        }
        position = 4;
    }
    else if (size == 127)
    {
        if (bytes.size() < 10)
        {
            return WSParse::Incomplete;
        }
        size = 0;
        for (size_t i = 0; i < 8; ++i)
        {
            size = (size << 8) | bytes[2 + i];
        }
        if ((size >> 63) != 0 || size <= 0xFFFFu)
        {
            return WSParse::Invalid; // the most significant bit, or not the shortest form
        }
        position = 10;
    }

    if (header.masked)
    {
        if (bytes.size() < position + 4)
        {
            return WSParse::Incomplete;
        }
        for (size_t i = 0; i < 4; ++i)
        {
            header.mask[i] = bytes[position + i];
        }
        position += 4;
    }

    header.payload_size = size;
    header.header_size = position;
    return WSParse::Complete;
}

/*
 * @brief Write a frame header
 * @param mask The mask of a client frame; nullptr: not masked (server frame)
 * @return Bytes written (at most kWSMaxHeaderBytes)
 */
inline size_t ws_write_header(uint8_t* out, WSOpcode opcode, bool fin, uint64_t payload_size,
                              uint8_t const* mask) noexcept
{
    size_t position = 0;
    out[position++] = static_cast<uint8_t>((fin ? 0x80u : 0u) | static_cast<uint8_t>(opcode));
    uint8_t const mask_bit = mask != nullptr ? 0x80u : 0u;
    if (payload_size < 126)
    {
        out[position++] = static_cast<uint8_t>(mask_bit | payload_size);
    }
    else if (payload_size <= 0xFFFFu)
    {
        out[position++] = static_cast<uint8_t>(mask_bit | 126u);
        out[position++] = static_cast<uint8_t>(payload_size >> 8);
        out[position++] = static_cast<uint8_t>(payload_size);
    }
    else
    {
        out[position++] = static_cast<uint8_t>(mask_bit | 127u);
        for (int i = 7; i >= 0; --i)
        {
            out[position++] = static_cast<uint8_t>(payload_size >> (8 * i));
        }
    }
    if (mask != nullptr)
    {
        for (size_t i = 0; i < 4; ++i)
        {
            out[position++] = mask[i];
        }
    }
    return position;
}

/* XOR with the mask; offset is the position of bytes[0] in the payload */
inline void ws_apply_mask(uint8_t* bytes, size_t size, uint8_t const* mask, size_t offset = 0) noexcept
{
    for (size_t i = 0; i < size; ++i)
    {
        bytes[i] = static_cast<uint8_t>(bytes[i] ^ mask[(offset + i) & 3u]);
    }
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_WEBSOCKET_FRAME_HPP
