#pragma once

#include "SocketInternal.h"

#include <cstring>

// The sockaddr conversions both backends share. Included by Socket-Posix.cpp
// and Socket-Windows.cpp after their platform's socket headers, which declare
// the same sockaddr types and byte-order calls.
namespace eacp::UDP::detail
{

struct SocketAddress
{
    sockaddr_storage storage {};
    int length = 0;
};

// An IPv4 destination for an IPv6 socket, as the ::ffff:a.b.c.d address the
// socket's dual stack carries it under.
inline SocketAddress mappedToIpv6(const sockaddr_in& v4)
{
    auto address = SocketAddress {};
    auto& v6 = (sockaddr_in6&) address.storage;
    v6.sin6_family = AF_INET6;
    v6.sin6_port = v4.sin_port;
    v6.sin6_addr.s6_addr[10] = 0xff;
    v6.sin6_addr.s6_addr[11] = 0xff;
    std::memcpy(&v6.sin6_addr.s6_addr[12], &v4.sin_addr, 4);
    address.length = (int) sizeof(sockaddr_in6);
    return address;
}

// An IPv4 sender heard on a dual-stack socket reads as its plain IPv4 address,
// which sendTo maps back.
inline ResolvedAddress toResolved(const sockaddr* from)
{
    auto resolved = ResolvedAddress {};

    if (from->sa_family == AF_INET6)
    {
        const auto& v6 = *(const sockaddr_in6*) from;
        resolved.port = ntohs(v6.sin6_port);

        if (IN6_IS_ADDR_V4MAPPED(&v6.sin6_addr))
        {
            std::memcpy(resolved.bytes.data(), &v6.sin6_addr.s6_addr[12], 4);
            return resolved;
        }

        resolved.family = Family::ipv6;
        std::memcpy(resolved.bytes.data(), &v6.sin6_addr, 16);
        resolved.scopeId = (std::uint32_t) v6.sin6_scope_id;
        return resolved;
    }

    const auto& v4 = *(const sockaddr_in*) from;
    resolved.port = ntohs(v4.sin_port);
    std::memcpy(resolved.bytes.data(), &v4.sin_addr, 4);
    return resolved;
}

inline ResolvedAddress toResolved(const sockaddr_storage& from)
{
    return toResolved((const sockaddr*) &from);
}

inline SocketAddress toSocketAddress(const ResolvedAddress& resolved,
                                     Family socketFamily)
{
    if (resolved.family == Family::ipv6)
    {
        if (socketFamily == Family::ipv4)
            throw Error("An IPv6 address can't be reached from an IPv4 socket");

        auto address = SocketAddress {};
        auto& v6 = (sockaddr_in6&) address.storage;
        v6.sin6_family = AF_INET6;
        v6.sin6_port = htons(resolved.port);
        std::memcpy(&v6.sin6_addr, resolved.bytes.data(), 16);
        v6.sin6_scope_id = resolved.scopeId;
        address.length = (int) sizeof(sockaddr_in6);
        return address;
    }

    auto v4 = sockaddr_in {};
    v4.sin_family = AF_INET;
    v4.sin_port = htons(resolved.port);
    std::memcpy(&v4.sin_addr, resolved.bytes.data(), 4);

    if (socketFamily == Family::ipv6)
        return mappedToIpv6(v4);

    auto address = SocketAddress {};
    std::memcpy(&address.storage, &v4, sizeof(v4));
    address.length = (int) sizeof(sockaddr_in);
    return address;
}

// What an ipv6 socket sends to: the first IPv6 address, or else the first
// IPv4 one, mapped.
inline const ResolvedAddress& preferredFor(const Vector<ResolvedAddress>& found,
                                           Family family)
{
    if (family == Family::ipv6)
        for (const auto& candidate: found)
            if (candidate.family == Family::ipv6)
                return candidate;

    return found.front();
}

inline Address formatAddress(const ResolvedAddress& resolved)
{
    char host[INET6_ADDRSTRLEN] = {};
    auto family = resolved.family == Family::ipv6 ? AF_INET6 : AF_INET;
    ::inet_ntop(family, resolved.bytes.data(), host, sizeof(host));
    return {host, resolved.port};
}

} // namespace eacp::UDP::detail
