#pragma once

#include "NetworkInterfaces.h"

#include <array>

// The platform half of NetworkInterfaces, beside list():
// NetworkInterfaces-Posix.cpp (getifaddrs) and NetworkInterfaces-Windows.cpp
// (GetAdaptersAddresses).
namespace eacp::NetworkInterfaces::detail
{

struct NumericAddress
{
    IPFamily family = IPFamily::ipv4;

    // Network byte order: the first 4 for ipv4, all 16 for ipv6.
    std::array<std::uint8_t, 16> bytes {};
};

// A numeric IPv4 or IPv6 address (an IPv6 one's %scope suffix ignored);
// nullopt for anything else, a host name included.
std::optional<NumericAddress> parseNumeric(const std::string& text);

} // namespace eacp::NetworkInterfaces::detail
