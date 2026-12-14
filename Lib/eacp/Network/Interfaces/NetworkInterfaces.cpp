#include "NetworkInterfacesInternal.h"

#include <algorithm>

namespace eacp::NetworkInterfaces
{
namespace
{
int bitsIn(IPFamily family)
{
    return family == IPFamily::ipv4 ? 32 : 128;
}

bool sharePrefix(const detail::NumericAddress& first,
                 const detail::NumericAddress& second,
                 int prefixLength)
{
    if (first.family != second.family)
        return false;

    auto bits = std::clamp(prefixLength, 0, bitsIn(first.family));
    auto wholeBytes = (std::size_t) (bits / 8);

    if (!std::equal(first.bytes.begin(),
                    first.bytes.begin() + (std::ptrdiff_t) wholeBytes,
                    second.bytes.begin()))
        return false;

    auto remainingBits = bits % 8;

    if (remainingBits == 0)
        return true;

    auto mask = (std::uint8_t) (0xff << (8 - remainingBits));
    return (first.bytes[wholeBytes] & mask) == (second.bytes[wholeBytes] & mask);
}
} // namespace

bool isOnLocalSubnet(const std::string& host, const Vector<Interface>& interfaces)
{
    auto remote = detail::parseNumeric(host);

    if (!remote)
        return false;

    for (const auto& candidate: interfaces)
    {
        if (!candidate.isUp)
            continue;

        for (const auto& local: candidate.addresses)
        {
            auto parsed = detail::parseNumeric(local.address);

            if (parsed && sharePrefix(*remote, *parsed, local.prefixLength))
                return true;
        }
    }

    return false;
}

bool isOnLocalSubnet(const std::string& host)
{
    return isOnLocalSubnet(host, list());
}

} // namespace eacp::NetworkInterfaces
