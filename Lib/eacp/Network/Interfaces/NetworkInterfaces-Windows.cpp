#include "NetworkInterfacesInternal.h"

#include <eacp/Core/Utils/WinInclude.h>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <algorithm>

namespace eacp::NetworkInterfaces
{
namespace
{
// inet_pton and inet_ntop are Winsock calls, so Winsock is started once, as the
// TCP and UDP backends do.
void startWinsockForInterfaces()
{
    static auto started = []
    {
        auto data = WSADATA {};
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    (void) started;
}

std::string formatNumeric(int family, const void* bytes)
{
    char text[INET6_ADDRSTRLEN] = {};
    ::inet_ntop(family, bytes, text, sizeof(text));
    return text;
}

std::string maskFromPrefix(int family, int prefixLength)
{
    auto mask = std::array<std::uint8_t, 16> {};
    auto bits = std::clamp(prefixLength, 0, family == AF_INET ? 32 : 128);

    for (auto bit = 0; bit < bits; ++bit)
        mask[(std::size_t) (bit / 8)] |= (std::uint8_t) (0x80 >> (bit % 8));

    return formatNumeric(family, mask.data());
}

std::optional<InterfaceAddress> addressOf(const IP_ADAPTER_UNICAST_ADDRESS& unicast)
{
    const auto* socketAddress = unicast.Address.lpSockaddr;

    if (socketAddress == nullptr)
        return std::nullopt;

    auto result = InterfaceAddress {};
    result.prefixLength = (int) unicast.OnLinkPrefixLength;

    if (socketAddress->sa_family == AF_INET)
    {
        const auto& v4 = *(const sockaddr_in*) socketAddress;
        result.address = formatNumeric(AF_INET, &v4.sin_addr);
        result.netmask = maskFromPrefix(AF_INET, result.prefixLength);
        return result;
    }

    if (socketAddress->sa_family == AF_INET6)
    {
        const auto& v6 = *(const sockaddr_in6*) socketAddress;
        result.family = IPFamily::ipv6;
        result.address = formatNumeric(AF_INET6, &v6.sin6_addr);
        result.netmask = maskFromPrefix(AF_INET6, result.prefixLength);
        return result;
    }

    return std::nullopt;
}

// GetAdaptersAddresses says how much room it needs, which can grow between
// the asking and the second call, so it gets a few tries.
Vector<std::uint64_t> adapterTable()
{
    constexpr auto flags =
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    auto size = ULONG {16 * 1024};
    auto table = Vector<std::uint64_t> {};

    for (auto attempt = 0; attempt < 4; ++attempt)
    {
        table.resize((int) (size / sizeof(std::uint64_t) + 1));
        auto* adapters = (IP_ADAPTER_ADDRESSES*) table.data();
        auto result =
            ::GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, adapters, &size);

        if (result == NO_ERROR)
            return table;

        if (result != ERROR_BUFFER_OVERFLOW)
            break;
    }

    return {};
}
} // namespace

Vector<Interface> list()
{
    startWinsockForInterfaces();

    auto table = adapterTable();
    auto interfaces = Vector<Interface> {};

    if (table.empty())
        return interfaces;

    for (auto* adapter = (const IP_ADAPTER_ADDRESSES*) table.data();
         adapter != nullptr;
         adapter = adapter->Next)
    {
        auto found = Interface {};
        found.name = Strings::narrow(adapter->FriendlyName);
        found.isUp = adapter->OperStatus == IfOperStatusUp;
        found.isLoopback = adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK;

        for (auto* unicast = adapter->FirstUnicastAddress; unicast != nullptr;
             unicast = unicast->Next)
        {
            if (auto address = addressOf(*unicast))
                found.addresses.add(std::move(*address));
        }

        if (!found.addresses.empty())
            interfaces.add(std::move(found));
    }

    return interfaces;
}

std::optional<detail::NumericAddress> detail::parseNumeric(const std::string& text)
{
    startWinsockForInterfaces();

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
