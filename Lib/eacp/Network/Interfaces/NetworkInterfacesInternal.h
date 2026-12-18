#pragma once

#include "NetworkInterfaces.h"

#include <array>

namespace eacp::NetworkInterfaces::detail
{

struct NumericAddress
{
    IPFamily family = IPFamily::ipv4;

    // Network byte order: the first 4 for ipv4, all 16 for ipv6.
    std::array<std::uint8_t, 16> bytes {};
};

// Ignores an IPv6 %scope suffix; nullopt for a host name.
std::optional<NumericAddress> parseNumeric(const std::string& text);

} // namespace eacp::NetworkInterfaces::detail
