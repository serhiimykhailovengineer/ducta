/**
 * @file Inbox.hpp
 * @brief Private list of the bytes that a transport node receives in one frame
 *
 * The bytes of all pieces lie one after another in one buffer; the list refers to them.
 * - Embedded backend: the buffer has DUCTA_RECEIVE_BUFFER_BYTES.
 * - Standard backend: the buffer grows when necessary and is not made smaller.
 * The list has at most DUCTA_MAX_RECEIVED_PER_FRAME pieces on both backends.
 */

#ifndef DUCTA_NETWORK_PRIVATE_INBOX_HPP
#define DUCTA_NETWORK_PRIVATE_INBOX_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"
#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Core/Types/Span.hpp"
#include "ducta/Core/Types/Vector.hpp"

namespace ducta {
namespace Network {
namespace Private {

class Inbox
{
public:
    using Pieces = Span<Span<uint8_t const> const>;

public:
    Inbox()
    {
#if defined(DUCTA_USE_EMBEDDED_BACKEND)
        m_bytes.resize(m_bytes.max_size());
#endif
    }

    /* Remove all pieces */
    void clear() noexcept
    {
        m_used = 0;
        m_sizes.clear();
        m_pieces.clear();
    }

    bool empty() const noexcept
    {
        return m_sizes.empty();
    }

    /* true if the list can take one more piece */
    bool can_add_piece() const noexcept
    {
        return m_sizes.size() < DUCTA_MAX_RECEIVED_PER_FRAME;
    }

    /*
     * @brief Free space for the next bytes
     * @return At most `maximum` bytes; empty if fewer than `minimum` bytes are free
     */
    Span<uint8_t> space(size_t minimum, size_t maximum)
    {
#if defined(DUCTA_USE_EMBEDDED_BACKEND)
        size_t const free = m_bytes.size() - m_used;
        if (free < minimum || free == 0)
        {
            return {};
        }
        size_t const size = free < maximum ? free : maximum;
#else
        (void)minimum;
        size_t const size = maximum;
        if (m_bytes.size() < m_used + size)
        {
            m_bytes.resize(m_used + size);
        }
#endif
        return Span<uint8_t>{m_bytes.data() + m_used, size};
    }

    /*
     * @brief Keep `size` bytes at the start of the last space()
     * @param new_piece true: the bytes are a new piece; false: they are added to the last piece
     */
    void commit(size_t size, bool new_piece)
    {
        m_used += size;
        if (new_piece || m_sizes.empty())
        {
            m_sizes.push_back(size);
        }
        else
        {
            m_sizes.back() += size;
        }
    }

    /* The list of the pieces; valid until clear() */
    Pieces pieces()
    {
        m_pieces.clear();
        size_t offset = 0;
        for (size_t const size : m_sizes)
        {
            m_pieces.push_back(Span<uint8_t const>{m_bytes.data() + offset, size});
            offset += size;
        }
        return Pieces{m_pieces.data(), m_pieces.size()};
    }

private:
    Vector<uint8_t, DUCTA_RECEIVE_BUFFER_BYTES> m_bytes;
    size_t m_used = 0;
    Vector<size_t, DUCTA_MAX_RECEIVED_PER_FRAME> m_sizes;
    Vector<Span<uint8_t const>, DUCTA_MAX_RECEIVED_PER_FRAME> m_pieces;
};

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_INBOX_HPP
