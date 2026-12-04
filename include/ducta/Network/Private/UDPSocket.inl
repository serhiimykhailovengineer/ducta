/**
 * @file UdpSocket.inl
 * @brief Implementation of UdpSocket for the selected backend
 */

#ifndef DUCTA_NETWORK_UDP_SOCKET_INL
#define DUCTA_NETWORK_UDP_SOCKET_INL

#include "ducta/Network/UDPSocket.hpp"

#include "ducta/Network/Private/Backend.hpp"
#include "ducta/Network/Private/Timeout.hpp"

#if DUCTA_NETWORK_BACKEND == DUCTA_NETWORK_BACKEND_ARDUINO
#include "ducta/Network/Private/Arduino/UDPSocket.inl"
#else
#include "ducta/Network/Private/Sockets/UDPSocket.inl"
#endif

#endif // DUCTA_NETWORK_UDP_SOCKET_INL
