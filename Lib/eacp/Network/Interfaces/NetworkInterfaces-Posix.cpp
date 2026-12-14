#include "NetworkInterfacesInternal.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <bit>
#include <cstring>

namespace eacp::NetworkInterfaces
{
namespace
{
std::string formatNumeric(int family, const void* bytes)
{
    char text[INET6_ADDRSTRLEN] = {};
    ::inet_ntop(family, bytes, text, sizeof(text));
    return text;
}

int countOneBits(const std::uint8_t* mask, int size)
{
    auto ones = 0;

    for (auto i = 0; i < size; ++i)
        ones += std::popcount(mask[i]);

    return ones;
}

// macOS and iOS hand a link-local IPv6 address back with its interface index
// written into the second 16-bit group (fe80:4::1); the address itself has
// zeros there.
void clearEmbeddedScope(in6_addr& address)
{
    if (address.s6_addr[0] == 0xfe && (address.s6_addr[1] & 0xc0) == 0x80)
    {
        address.s6_addr[2] = 0;
        address.s6_addr[3] = 0;
    }
}

std::optional<InterfaceAddress> addressOf(const ifaddrs& entry)
{
    if (entry.ifa_addr == nullptr)
        return std::nullopt;

    auto result = InterfaceAddress {};

    if (entry.ifa_addr->sa_family == AF_INET)
    {
        const auto& v4 = *(const sockaddr_in*) entry.ifa_addr;
        auto mask = in_addr {};

        if (entry.ifa_netmask != nullptr)
            mask = ((const sockaddr_in*) entry.ifa_netmask)->sin_addr;

        result.address = formatNumeric(AF_INET, &v4.sin_addr);
        result.netmask = formatNumeric(AF_INET, &mask);
        result.prefixLength = countOneBits((const std::uint8_t*) &mask, 4);
        return result;
    }

    if (entry.ifa_addr->sa_family == AF_INET6)
    {
        auto address = ((const sockaddr_in6*) entry.ifa_addr)->sin6_addr;
        auto mask = in6_addr {};

        if (entry.ifa_netmask != nullptr)
            mask = ((const sockaddr_in6*) entry.ifa_netmask)->sin6_addr;

        clearEmbeddedScope(address);
        result.family = IPFamily::ipv6;
        result.address = formatNumeric(AF_INET6, &address);
        result.netmask = formatNumeric(AF_INET6, &mask);
        result.prefixLength = countOneBits(mask.s6_addr, 16);
        return result;
    }

    return std::nullopt;
}

Interface& interfaceNamed(Vector<Interface>& interfaces, const char* name)
{
    for (auto& existing: interfaces)
        if (existing.name == name)
            return existing;

    auto& added = interfaces.create();
    added.name = name;
    return added;
}
} // namespace

Vector<Interface> list()
{
    ifaddrs* all = nullptr;

    if (::getifaddrs(&all) != 0)
        return {};

    auto interfaces = Vector<Interface> {};

    for (auto* entry = all; entry != nullptr; entry = entry->ifa_next)
    {
        auto address = addressOf(*entry);

        if (!address)
            continue;

        auto& owner = interfaceNamed(interfaces, entry->ifa_name);
        owner.isUp = (entry->ifa_flags & IFF_UP) != 0;
        owner.isLoopback = (entry->ifa_flags & IFF_LOOPBACK) != 0;
        owner.addresses.add(std::move(*address));
    }

    ::freeifaddrs(all);
    return interfaces;
}

std::optional<detail::NumericAddress> detail::parseNumeric(const std::string& text)
{
    auto parsed = NumericAddress {};

    if (::inet_pton(AF_INET, text.c_str(), parsed.bytes.data()) == 1)
        return parsed;

    auto withoutScope = text.substr(0, text.find('%'));

    if (::inet_pton(AF_INET6, withoutScope.c_str(), parsed.bytes.data()) == 1)
    {
        parsed.family = IPFamily::ipv6;
        return parsed;
    }

    return std::nullopt;
}

} // namespace eacp::NetworkInterfaces
