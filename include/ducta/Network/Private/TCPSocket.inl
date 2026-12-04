/**
 * @file TCPSocket.inl
 * @brief Implementation of TCPSocket for the selected backend
 */

#ifndef DUCTA_NETWORK_TCP_SOCKET_INL
#define DUCTA_NETWORK_TCP_SOCKET_INL

#include "ducta/Network/TCPSocket.hpp"

#include "ducta/Network/Private/Backend.hpp"
#include "ducta/Network/Private/Timeout.hpp"

#if DUCTA_NETWORK_BACKEND == DUCTA_NETWORK_BACKEND_ARDUINO
#include "ducta/Network/Private/Arduino/TCPSocket.inl"
#else
#include "ducta/Network/Private/Sockets/TCPSocket.inl"
#endif

#endif // DUCTA_NETWORK_TCP_SOCKET_INL
