#ifndef DUCTA_NETWORK_PRIVATE_SHM_TRANSPORT_HPP
#define DUCTA_NETWORK_PRIVATE_SHM_TRANSPORT_HPP

#include "ducta/Chrono/Chrono.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Network/Private/Error.hpp"
#include "ducta/Network/Private/ShmMapping.hpp"
#include "ducta/Network/Private/Transport.hpp"
#include "ducta/Utils/Log.hpp"

namespace ducta {
namespace Network {
namespace Private {

class ShmTransport final : public Transport
{
public:
    ~ShmTransport() override { close(); }

    Expected<void, Error> open(StringView segment, uint32_t capacity)
    {
#if !defined(_WIN32)
        m_name += '/';
#endif
        m_name += "ducta.";
        m_name.append(segment.data(), segment.size());
        if (capacity == 0)
        {
            poll();
            return {};
        }

        uint64_t session = 0;
        if (!shm_random_session(session))
        {
            return Unexpected<Error>{make_error("SHM: Cannot create a session ID")};
        }
#if defined(_WIN32)
        String<DUCTA_CONFIG_MAX_STRING_LENGTH + 16> lock_name{"ducta-writer."};
        lock_name.append(segment.data(), segment.size());
        m_writer_lock = ::CreateEventA(nullptr, TRUE, FALSE, lock_name.c_str());
        if (m_writer_lock == nullptr || ::GetLastError() == ERROR_ALREADY_EXISTS)
        {
            close();
            return Unexpected<Error>{make_error("SHM: Cannot open the writer lock")};
        }
#endif
        if (!m_mapping.create(m_name.c_str(), shm_header_bytes + capacity))
        {
            close();
            return Unexpected<Error>{make_error("SHM: Cannot create the segment")};
        }

        m_writer = true;
        m_capacity = capacity;
        auto* header = m_mapping.data;
        shm_store(header + shm_session_offset, 0);
        shm_store(header + shm_position_offset, 0);
        shm_store(header + shm_limit_offset, 0);
        for (size_t i = 0; i < sizeof(shm_magic); ++i)
        {
            shm_byte(header + i, shm_magic[i]);
        }
        shm_u32(header + 8, 1);
        shm_u32(header + 12, shm_header_bytes);
        shm_u32(header + 16, capacity);
        shm_store(header + shm_session_offset, session);
        return {};
    }

    void poll() override
    {
        if (m_writer)
        {
            return;
        }
        auto const now = Chrono::getSteadyTimestampUS();
        if (m_retry && now < m_next_probe)
        {
            return;
        }
        m_next_probe = now + Chrono::TimestampUS{1000000};
        m_retry = true;

        ShmMapping candidate;
        if (candidate.open(m_name.c_str()) && accept_session(candidate))
        {
            m_mapping.swap(candidate);
        }
    }

    void send(Span<uint8_t const> bytes, Format) override
    {
        if (!m_writer)
        {
            return;
        }
        if (m_capacity < 16 || bytes.size() > m_capacity / 2 - 4)
        {
            if (!m_large_reported)
            {
                m_large_reported = true;
                DUCTA_LOG_WARNING("SHM: The entry exceeds half of the ring capacity.");
            }
            return;
        }

        size_t const size = entry_size(bytes.size());
        size_t offset = m_position & (m_capacity - 1);
        size_t const tail = m_capacity - offset;
        auto* header = m_mapping.data;
        auto* data = header + shm_header_bytes;
        bool const wrap = size > tail;
        uint64_t const end = m_position + size + (wrap ? tail : 0);
        shm_store(header + shm_limit_offset, end);
        if (wrap)
        {
            shm_u32(data + offset, shm_wrap);
            offset = 0;
        }
        shm_u32(data + offset, static_cast<uint32_t>(bytes.size()));
        for (size_t i = 0; i < bytes.size(); ++i)
        {
            shm_byte(data + offset + 4 + i, bytes[i]);
        }
        for (size_t i = 4 + bytes.size(); i < size; ++i)
        {
            shm_byte(data + offset + i, 0);
        }
        shm_store(header + shm_position_offset, end);
        m_position = end;
    }

    void receive(Inbox& inbox) override
    {
        if (m_writer || m_mapping.data == nullptr)
        {
            return;
        }
        auto* header = m_mapping.data;
        if (shm_load(header + shm_session_offset) != m_session)
        {
            accept_session(m_mapping);
            return;
        }
        auto const end = shm_load(header + shm_position_offset);
        if (end - m_position > m_capacity)
        {
            lose(end);
            return;
        }

        auto* data = header + shm_header_bytes;
        while (m_position < end && inbox.can_add_piece())
        {
            size_t const offset = m_position & (m_capacity - 1);
            size_t const tail = m_capacity - offset;
            if (tail < 4)
            {
                lose(end);
                return;
            }
            if (!can_copy(header))
            {
                return;
            }
            size_t const length = shm_u32(data + offset);
            if (length != shm_wrap && (m_capacity < 16 || length > m_capacity / 2 - 4))
            {
                lose(end);
                return;
            }
            size_t const size = length == shm_wrap ? tail : entry_size(length);
            if ((length == shm_wrap ? offset == 0 : size > m_capacity / 2 || size > tail) ||
                size > end - m_position)
            {
                lose(end);
                return;
            }
            if (length != shm_wrap)
            {
                auto space = inbox.space(length, length);
                if (space.size() != length)
                {
#if defined(DUCTA_USE_EMBEDDED_BACKEND)
                    if (length > DUCTA_RECEIVE_BUFFER_BYTES)
                    {
                        lose(m_position + size);
                    }
#endif
                    return;
                }
                for (size_t i = 0; i < length; ++i)
                {
                    space[i] = shm_byte(data + offset + 4 + i);
                }
                if (!can_copy(header))
                {
                    return;
                }
                inbox.commit(length, true);
            }
            else if (!can_copy(header))
            {
                return;
            }
            m_position += size;
        }
    }

    void discard() override {}

    bool connected() const noexcept override { return m_writer; }

    void close() noexcept override
    {
        m_mapping.close();
#if defined(_WIN32)
        if (m_writer_lock != nullptr)
        {
            ::CloseHandle(m_writer_lock);
            m_writer_lock = nullptr;
        }
#else
        if (m_writer)
        {
            ::shm_unlink(m_name.c_str());
        }
#endif
        m_writer = false;
    }

private:
    static size_t entry_size(size_t payload) noexcept
    {
        return (payload + 11) & ~size_t{7};
    }

    bool accept_session(ShmMapping& mapping)
    {
        auto* header = mapping.data;
        auto const session = shm_load(header + shm_session_offset);
        if (session == 0 || session == m_session)
        {
            return false;
        }
        for (size_t i = 0; i < sizeof(shm_magic); ++i)
        {
            if (shm_byte(header + i) != shm_magic[i])
            {
                return false;
            }
        }
        uint32_t const capacity = shm_u32(header + 16);
        auto const position = shm_load(header + shm_position_offset);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if (shm_u32(header + 8) != 1 || shm_u32(header + 12) != shm_header_bytes ||
            !shm_capacity_valid(capacity) || capacity > mapping.size - shm_header_bytes ||
            position % 8 != 0 || shm_load(header + shm_session_offset) != session)
        {
            return false;
        }
        m_session = session;
        m_position = position;
        m_capacity = capacity;
        return true;
    }

    bool can_copy(uint8_t* header)
    {
        std::atomic_thread_fence(std::memory_order_seq_cst);
        auto const limit = shm_load(header + shm_limit_offset);
        auto const written = shm_load(header + shm_position_offset);
        if (shm_load(header + shm_session_offset) != m_session)
        {
            accept_session(m_mapping);
            return false;
        }
        if (limit - m_position > m_capacity || written - m_position > m_capacity)
        {
            lose(written);
            return false;
        }
        return true;
    }

    void lose(uint64_t position)
    {
        DUCTA_LOG_WARNING("SHM: The reader lost data in {}.", StringView{m_name.data(), m_name.size()});
        m_position = position;
    }

    String<DUCTA_CONFIG_MAX_STRING_LENGTH + 16> m_name;
    ShmMapping m_mapping;
    Chrono::TimestampUS m_next_probe{0};
    uint64_t m_session = 0;
    uint64_t m_position = 0;
    uint32_t m_capacity = 0;
    bool m_writer = false;
    bool m_retry = false;
    bool m_large_reported = false;
#if defined(_WIN32)
    HANDLE m_writer_lock = nullptr;
#endif
};

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_SHM_TRANSPORT_HPP
