/**
 * @file UdpSocket.inl
 * @brief Implementation of UdpSocket for the selected backend
 */

#ifndef DUCTA_NETWORK_UDP_SOCKET_INL
#define DUCTA_NETWORK_UDP_SOCKET_INL

#include "ducta/Network/UDPSocket.hpp"

#include "ducta/Network/Private/Backend.hpp"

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

#if DUCTA_NETWORK_BACKEND == DUCTA_NETWORK_BACKEND_ARDUINO
#include "ducta/Network/Private/Arduino/UDPSocket.inl"
#else
#include "ducta/Network/Private/Sockets/UDPSocket.inl"
#endif

#endif // DUCTA_NETWORK_UDP_SOCKET_INL
