/**
 * @file Socket.hpp
 * @brief Private layer over the Arduino WiFi classes (ESP8266 core; also Arduino-ESP32)
 */

#ifndef DUCTA_NETWORK_PRIVATE_ARDUINO_SOCKET_HPP
#define DUCTA_NETWORK_PRIVATE_ARDUINO_SOCKET_HPP

#include <Arduino.h>
#if defined(ARDUINO_ARCH_ESP8266)
#include <ESP8266WiFi.h>
#else
#include <WiFi.h>
#endif
#include <WiFiUdp.h>

#include "ducta/Core/Algorithms/Format.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/Expected.hpp"
#include "ducta/Core/Types/StringView.hpp"
#include "ducta/Network/Address.hpp"
#include "ducta/Network/Private/Error.hpp"

namespace ducta {
namespace Network {
namespace Private {

/* State of a UDP socket */
struct UDPHandle
{
    WiFiUDP udp;
    bool open = false;
};

/* State of a TCP socket: a connection (client) or a listening server */
struct TCPHandle
{
    WiFiClient client;
    WiFiServer* server = nullptr;
    bool connection_open = false;
};

inline IPAddress to_native(Address const& address)
{
    auto const& octets = address.octets();
    return IPAddress(octets[0], octets[1], octets[2], octets[3]);
}

inline Address::Octets octets_of(IPAddress const& address)
{
    return Address::Octets{address[0], address[1], address[2], address[3]};
}

/* IPv4 address of a host name (blocks while the name is resolved) */
inline Expected<Address::Octets, Error> resolve_host(char const* name)
{
    IPAddress address;
    if (WiFi.hostByName(name, address) != 1)
    {
        Error error;
        format_to(error.message, "resolve '{}': no IPv4 address", StringView{name});
        return Unexpected<Error>{error};
    }
    return octets_of(address);
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_ARDUINO_SOCKET_HPP
