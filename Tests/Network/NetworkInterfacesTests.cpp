#include "Common.h"

using namespace nano;

namespace NetworkInterfacesTests
{
using eacp::IPFamily;
using eacp::Vector;
using eacp::NetworkInterfaces::Interface;
using eacp::NetworkInterfaces::InterfaceAddress;
using eacp::NetworkInterfaces::isOnLocalSubnet;

namespace
{
Interface lanInterface(Vector<InterfaceAddress> addresses, bool isUp = true)
{
    auto lan = Interface {};
    lan.name = "test0";
    lan.isUp = isUp;
    lan.addresses = std::move(addresses);
    return lan;
}

InterfaceAddress ipv4(std::string address, std::string netmask, int prefixLength)
{
    return {IPFamily::ipv4, std::move(address), std::move(netmask), prefixLength};
}

InterfaceAddress ipv6(std::string address, int prefixLength)
{
    return {IPFamily::ipv6, std::move(address), {}, prefixLength};
}
} // namespace

auto tInterfacesLoopback =
    test("NetworkInterfaces/listHasTheLoopbackInterfaceAndItsSubnet") = []
{
    auto interfaces = eacp::NetworkInterfaces::list();
    auto found = false;

    check(!interfaces.empty());

    for (const auto& candidate: interfaces)
    {
        for (const auto& address: candidate.addresses)
        {
            if (address.address != "127.0.0.1")
                continue;

            found = true;
            check(candidate.isLoopback);
            check(candidate.isUp);
            check(address.family == IPFamily::ipv4);
            check(address.netmask == "255.0.0.0");
            check(address.prefixLength == 8);
        }
    }

    check(found);
};

auto tInterfacesShape = test("NetworkInterfaces/everyAddressIsNamedAndSized") = []
{
    for (const auto& candidate: eacp::NetworkInterfaces::list())
    {
        check(!candidate.name.empty());
        check(!candidate.addresses.empty());

        for (const auto& address: candidate.addresses)
        {
            auto isIpv4 = address.family == IPFamily::ipv4;
            auto separator = isIpv4 ? '.' : ':';

            check(address.address.find(separator) != std::string::npos);
            check(address.netmask.find(separator) != std::string::npos);
            check(address.prefixLength >= 0);
            check(address.prefixLength <= (isIpv4 ? 32 : 128));
        }
    }
};

auto tInterfacesLocalHost =
    test("NetworkInterfaces/thisMachineIsOnItsOwnSubnet") = []
{
    check(isOnLocalSubnet("127.0.0.1"));
    check(isOnLocalSubnet("127.1.2.3"));
};

auto tInterfacesNotLocal = test("NetworkInterfaces/othersAreNotOnALocalSubnet") = []
{
    // 192.0.2.0/24 (TEST-NET-1) is reserved for documentation: no LAN uses it.
    check(!isOnLocalSubnet("192.0.2.1"));
    check(!isOnLocalSubnet("localhost"));
    check(!isOnLocalSubnet("not an address"));
    check(!isOnLocalSubnet(""));
};

auto tInterfacesIpv4Subnet = test("NetworkInterfaces/matchesAnIpv4Subnet") = []
{
    auto interfaces = Vector<Interface> {};
    interfaces.add(lanInterface({ipv4("192.168.1.20", "255.255.255.0", 24),
                                 ipv4("10.16.0.1", "255.240.0.0", 12)}));

    check(isOnLocalSubnet("192.168.1.200", interfaces));
    check(!isOnLocalSubnet("192.168.2.1", interfaces));
    check(isOnLocalSubnet("10.31.255.255", interfaces));
    check(!isOnLocalSubnet("10.32.0.1", interfaces));
    check(!isOnLocalSubnet("fd00::1", interfaces));
};

auto tInterfacesIpv6Subnet = test("NetworkInterfaces/matchesAnIpv6Subnet") = []
{
    auto interfaces = Vector<Interface> {};
    interfaces.add(lanInterface({ipv6("fd00:1::1", 64)}));

    check(isOnLocalSubnet("fd00:1::5", interfaces));
    check(isOnLocalSubnet("fd00:1::5%3", interfaces));
    check(!isOnLocalSubnet("fd00:2::1", interfaces));
    check(!isOnLocalSubnet("192.168.1.1", interfaces));
};

auto tInterfacesDown = test("NetworkInterfaces/anInterfaceThatIsDownIsNotLocal") = []
{
    auto interfaces = Vector<Interface> {};
    interfaces.add(lanInterface({ipv4("192.168.1.20", "255.255.255.0", 24)}, false));

    check(!isOnLocalSubnet("192.168.1.200", interfaces));
};

} // namespace NetworkInterfacesTests
