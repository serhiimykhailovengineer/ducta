/**
 * @file Random.hpp
 * @brief Private secure random bytes for the WebSocket key and the masks of client frames
 *
 * RFC 6455 (10.3) requires masks that the network cannot predict. Each platform gives them from
 * its own secure source:
 * - Windows: BCryptGenRandom (link bcrypt);
 * - macOS, BSD: arc4random_buf;
 * - Linux: getrandom, or /dev/urandom if the kernel has no getrandom;
 * - ESP32 (ESP-IDF, Arduino): esp_fill_random (the hardware generator; secure with WiFi on);
 * - ESP8266 (Arduino): os_get_random (the hardware generator).
 * There is no weak fallback: if the source fails, the call returns false.
 */

#ifndef DUCTA_NETWORK_PRIVATE_WEBSOCKET_RANDOM_HPP
#define DUCTA_NETWORK_PRIVATE_WEBSOCKET_RANDOM_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Types/Integers.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#elif defined(ESP_PLATFORM)
#if __has_include(<esp_random.h>)
#include <esp_random.h>
#else
#include <esp_system.h>
#endif
#elif defined(ARDUINO_ARCH_ESP8266)
#include <osapi.h>
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#include <stdlib.h>
#elif defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <sys/random.h>
#include <unistd.h>
#else
#error "ducta/Network: no secure random source for this platform (WebSocket); define DUCTA_NETWORK_WEBSOCKET=0"
#endif

namespace ducta {
namespace Network {
namespace Private {

/* Fill bytes from the secure source of the platform; false if the source failed */
inline bool secure_random(uint8_t* bytes, size_t size) noexcept
{
    if (size == 0)
    {
        return true;
    }
#if defined(_WIN32)
    return BCRYPT_SUCCESS(::BCryptGenRandom(nullptr, bytes, static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
#elif defined(ESP_PLATFORM)
    ::esp_fill_random(bytes, size);
    return true;
#elif defined(ARDUINO_ARCH_ESP8266)
    return ::os_get_random(bytes, size) == 0;
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
    ::arc4random_buf(bytes, size);
    return true;
#else
    size_t done = 0;
    while (done < size)
    {
        ssize_t const got = ::getrandom(bytes + done, size - done, 0);
        if (got > 0)
        {
            done += static_cast<size_t>(got);
        }
        else if (got < 0 && errno == EINTR)
        {
            continue;
        }
        else if (got < 0 && errno == ENOSYS)
        {
            int const file = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
            if (file < 0)
            {
                return false;
            }
            while (done < size)
            {
                ssize_t const read_size = ::read(file, bytes + done, size - done);
                if (read_size > 0)
                {
                    done += static_cast<size_t>(read_size);
                }
                else if (read_size < 0 && errno == EINTR)
                {
                    continue;
                }
                else
                {
                    ::close(file);
                    return false;
                }
            }
            ::close(file);
            return true;
        }
        else
        {
            return false;
        }
    }
    return true;
#endif
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_WEBSOCKET_RANDOM_HPP
