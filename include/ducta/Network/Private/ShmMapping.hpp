#ifndef DUCTA_NETWORK_PRIVATE_SHM_MAPPING_HPP
#define DUCTA_NETWORK_PRIVATE_SHM_MAPPING_HPP

#include <atomic>
#include <utility>

#include "ducta/Core/Types/Integers.hpp"
#include "ducta/Network/Private/WebSocket/Random.hpp"

#if defined(_MSC_VER)
#include <intrin.h>
#endif

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ducta {
namespace Network {
namespace Private {

inline constexpr size_t shm_header_bytes = 64;
inline constexpr size_t shm_session_offset = 24;
inline constexpr size_t shm_position_offset = 32;
inline constexpr size_t shm_limit_offset = 40;
inline constexpr uint32_t shm_wrap = 0xffffffffu;
inline constexpr uint8_t shm_magic[] = {'D', 'U', 'C', 'T', 'A', 'S', 'H', 'M'};

inline bool shm_random_session(uint64_t& session) noexcept
{
#if defined(__linux__)
    return ::getrandom(&session, sizeof(session), GRND_NONBLOCK) == static_cast<ssize_t>(sizeof(session)) &&
           session != 0;
#else
    return secure_random(reinterpret_cast<uint8_t*>(&session), sizeof(session)) && session != 0;
#endif
}

class ShmMapping
{
public:
    ShmMapping() = default;
    ~ShmMapping() { close(); }
    ShmMapping(ShmMapping const&) = delete;
    ShmMapping& operator=(ShmMapping const&) = delete;

    bool create(char const* name, size_t size)
    {
#if defined(_WIN32)
        m_file = ::CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                     static_cast<DWORD>(size), name);
        return map(size);
#else
        int const file = ::shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (file < 0)
        {
            return false;
        }
        bool const ready = ::ftruncate(file, static_cast<off_t>(size)) == 0 &&
                           map(file, size, PROT_READ | PROT_WRITE);
        ::close(file);
        if (!ready)
        {
            ::shm_unlink(name);
        }
        return ready;
#endif
    }

    bool open(char const* name)
    {
#if defined(_WIN32)
        m_file = ::OpenFileMappingA(FILE_MAP_WRITE, FALSE, name);
        return map(0);
#else
        int const file = ::shm_open(name, O_RDONLY, 0);
        if (file < 0)
        {
            return false;
        }
        struct stat info{};
        bool const ready = ::fstat(file, &info) == 0 &&
                           info.st_size >= static_cast<off_t>(shm_header_bytes) &&
                           static_cast<uint64_t>(info.st_size) <= uint64_t{0x80000000u} + shm_header_bytes &&
                           map(file, static_cast<size_t>(info.st_size), PROT_READ);
        ::close(file);
        return ready;
#endif
    }

    void close() noexcept
    {
#if defined(_WIN32)
        if (data != nullptr)
        {
            ::UnmapViewOfFile(data);
        }
        if (m_file != nullptr)
        {
            ::CloseHandle(m_file);
            m_file = nullptr;
        }
#else
        if (data != nullptr)
        {
            ::munmap(data, size);
        }
#endif
        data = nullptr;
        size = 0;
    }

    void swap(ShmMapping& other) noexcept
    {
        std::swap(data, other.data);
        std::swap(size, other.size);
#if defined(_WIN32)
        std::swap(m_file, other.m_file);
#endif
    }

    uint8_t* data = nullptr;
    size_t size = 0;

private:
#if defined(_WIN32)
    bool map(size_t length)
    {
        if (m_file == nullptr)
        {
            return false;
        }
        data = static_cast<uint8_t*>(::MapViewOfFile(m_file, FILE_MAP_WRITE, 0, 0, length));
        MEMORY_BASIC_INFORMATION info{};
        if (data == nullptr || ::VirtualQuery(data, &info, sizeof(info)) == 0)
        {
            close();
            return false;
        }
        size = info.RegionSize;
        return size >= shm_header_bytes;
    }

    HANDLE m_file = nullptr;
#else
    bool map(int file, size_t length, int protection)
    {
        void* const address = ::mmap(nullptr, length, protection, MAP_SHARED, file, 0);
        if (address == MAP_FAILED)
        {
            return false;
        }
        data = static_cast<uint8_t*>(address);
        size = length;
        return true;
    }
#endif
};

inline uint64_t shm_native64(uint64_t value) noexcept
{
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap64(value);
#else
    return value;
#endif
}

/* Header counters must use one atomic access. */
inline uint64_t shm_load(uint8_t* address) noexcept
{
#if defined(_MSC_VER)
    return shm_native64(static_cast<uint64_t>(
        ::InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(address), 0, 0)));
#else
    static_assert(__atomic_always_lock_free(sizeof(uint64_t), nullptr), "SHM requires lock-free 64-bit atomics");
    return shm_native64(__atomic_load_n(reinterpret_cast<uint64_t*>(address), __ATOMIC_ACQUIRE));
#endif
}

/* Use a full barrier before the writer changes bytes after this store. */
inline void shm_store(uint8_t* address, uint64_t value) noexcept
{
#if defined(_MSC_VER)
    ::InterlockedExchange64(reinterpret_cast<volatile LONG64*>(address), static_cast<LONG64>(shm_native64(value)));
#else
    __atomic_exchange_n(reinterpret_cast<uint64_t*>(address), shm_native64(value), __ATOMIC_SEQ_CST);
#endif
}

inline uint8_t shm_byte(uint8_t* address) noexcept
{
#if defined(_MSC_VER)
    return static_cast<uint8_t>(_InterlockedOr8(reinterpret_cast<volatile char*>(address), 0));
#else
    return __atomic_load_n(address, __ATOMIC_RELAXED);
#endif
}

inline void shm_byte(uint8_t* address, uint8_t value) noexcept
{
#if defined(_MSC_VER)
    _InterlockedExchange8(reinterpret_cast<volatile char*>(address), static_cast<char>(value));
#else
    __atomic_store_n(address, value, __ATOMIC_RELAXED);
#endif
}

inline uint32_t shm_u32(uint8_t* address) noexcept
{
    uint32_t result = 0;
    for (size_t i = 0; i < 4; ++i)
    {
        result |= static_cast<uint32_t>(shm_byte(address + i)) << (8 * i);
    }
    return result;
}

inline void shm_u32(uint8_t* address, uint32_t value) noexcept
{
    for (size_t i = 0; i < 4; ++i)
    {
        shm_byte(address + i, static_cast<uint8_t>(value >> (8 * i)));
    }
}

template <class Name>
bool valid_shm_name(Name const& name)
{
#if defined(__APPLE__)
    if (name.size() > 24)
    {
        return false;
    }
#endif
    for (char character : name)
    {
        if (character == '/' || character == '\\' || character == '\0')
        {
            return false;
        }
    }
    return !name.empty();
}

inline bool shm_capacity_valid(uint32_t capacity) noexcept
{
    return capacity != 0 && (capacity & (capacity - 1)) == 0;
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_SHM_MAPPING_HPP
