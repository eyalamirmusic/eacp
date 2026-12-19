#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp
{

// any serves other machines, and may make a host firewall prompt the user.
enum class BindInterface
{
    loopback,
    any,
};

enum class IPFamily
{
    ipv4,
    ipv6,
};

} // namespace eacp
