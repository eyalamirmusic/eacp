#pragma once

#include "../Common.h"

namespace eacp::NetworkInterfaces
{

struct InterfaceAddress
{
    IPFamily family = IPFamily::ipv4;

    // Numeric: "192.168.1.20", "fe80::1c2b:3aff:fe4d:5e6f".
    std::string address;

    // "255.255.255.0" and 24.
    std::string netmask;
    int prefixLength = 0;

    bool operator==(const InterfaceAddress&) const = default;
};

struct Interface
{
    // "en0", "eth0"; on Windows the friendly name, such as "Wi-Fi".
    std::string name;

    bool isUp = false;
    bool isLoopback = false;

    Vector<InterfaceAddress> addresses;
};

// Interfaces holding an IPv4 or IPv6 address, loopback included, in OS order.
Vector<Interface> list();

// host must be a numeric address; a host name is never looked up and is false.
bool isOnLocalSubnet(const std::string& host);
bool isOnLocalSubnet(const std::string& host, const Vector<Interface>& interfaces);

} // namespace eacp::NetworkInterfaces
