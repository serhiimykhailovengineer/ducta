/**
 * @file Timeout.hpp
 * @brief Private conversion of socket timeouts
 */

#ifndef DUCTA_NETWORK_PRIVATE_TIMEOUT_HPP
#define DUCTA_NETWORK_PRIVATE_TIMEOUT_HPP

#include "ducta/Chrono/Chrono.hpp"

namespace ducta {
namespace Network {
namespace Private {

/* Milliseconds of a timeout, rounded up, so that a short timeout does not become zero */
inline int timeout_milliseconds(Chrono::TimestampUS timeout) noexcept
{
    auto const microseconds = timeout.count() > 0 ? timeout.count() : 0;
    auto const milliseconds = (microseconds + 999) / 1000;
    return milliseconds > 0x7FFFFFFF ? 0x7FFFFFFF : static_cast<int>(milliseconds);
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_TIMEOUT_HPP
