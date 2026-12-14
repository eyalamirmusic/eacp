#pragma once

#include "../Common.h"

namespace eacp::NetworkInterfaces
{

// One address an interface holds, numeric, with the subnet it is on.
struct InterfaceAddress
{
    IPFamily family = IPFamily::ipv4;

    // "192.168.1.20", "fe80::1c2b:3aff:fe4d:5e6f".
    std::string address;

    // The subnet's mask spelled as an address ("255.255.255.0"), and the same
    // as a count of leading one bits (24).
    std::string netmask;
    int prefixLength = 0;

    bool operator==(const InterfaceAddress&) const = default;
};

struct Interface
{
    // "en0", "eth0", "lo"; on Windows the adapter's friendly name, such as
    // "Ethernet" or "Wi-Fi".
    std::string name;

    bool isUp = false;
    bool isLoopback = false;

    Vector<InterfaceAddress> addresses;
};

// This machine's network interfaces that hold an IPv4 or IPv6 address, the
// loopback one included, in the OS's order. Empty only if the OS will not
// list them.
Vector<Interface> list();

// Whether host - a numeric IPv4 or IPv6 address - is on the subnet of an
// address of an interface that is up: on the LAN, or this machine itself. A
// host name, which this never looks up, is false. The second form checks
// against a list() the caller already holds.
bool isOnLocalSubnet(const std::string& host);
bool isOnLocalSubnet(const std::string& host, const Vector<Interface>& interfaces);

} // namespace eacp::NetworkInterfaces
