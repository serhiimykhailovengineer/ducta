/**
 * @file Backend.hpp
 * @brief Selects the socket backend of the Network module
 *
 * DUCTA_NETWORK_BACKEND is one of:
 *   DUCTA_NETWORK_BACKEND_BSD      BSD sockets: Linux, macOS, ESP32 (lwIP, ESP-IDF and Arduino)
 *   DUCTA_NETWORK_BACKEND_WINSOCK  Winsock 2: Windows (link ws2_32)
 *   DUCTA_NETWORK_BACKEND_ARDUINO  Arduino WiFiUDP / WiFiClient / WiFiServer: ESP8266
 *
 * The backend is selected from the platform. Define DUCTA_NETWORK_BACKEND to select it
 * yourself (for example the Arduino backend on an ESP32).
 */

#ifndef DUCTA_NETWORK_PRIVATE_BACKEND_HPP
#define DUCTA_NETWORK_PRIVATE_BACKEND_HPP

#define DUCTA_NETWORK_BACKEND_BSD 1
#define DUCTA_NETWORK_BACKEND_WINSOCK 2
#define DUCTA_NETWORK_BACKEND_ARDUINO 3

#if !defined(DUCTA_NETWORK_BACKEND)
#if defined(_WIN32)
#define DUCTA_NETWORK_BACKEND DUCTA_NETWORK_BACKEND_WINSOCK
#elif defined(ARDUINO_ARCH_ESP8266)
#define DUCTA_NETWORK_BACKEND DUCTA_NETWORK_BACKEND_ARDUINO
#elif defined(__unix__) || defined(__APPLE__) || defined(ESP_PLATFORM)
#define DUCTA_NETWORK_BACKEND DUCTA_NETWORK_BACKEND_BSD
#else
#error "ducta/Network: no socket backend for this platform; define DUCTA_NETWORK_BACKEND"
#endif
#endif

#if DUCTA_NETWORK_BACKEND == DUCTA_NETWORK_BACKEND_ARDUINO
#include "ducta/Network/Private/Arduino/Socket.hpp"
#elif DUCTA_NETWORK_BACKEND == DUCTA_NETWORK_BACKEND_BSD || DUCTA_NETWORK_BACKEND == DUCTA_NETWORK_BACKEND_WINSOCK
#include "ducta/Network/Private/Sockets/Socket.hpp"
#else
#error "ducta/Network: DUCTA_NETWORK_BACKEND has an unknown value"
#endif

#endif // DUCTA_NETWORK_PRIVATE_BACKEND_HPP
