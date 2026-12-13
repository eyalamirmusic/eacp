#include "SocketInternal.h"

#include <eacp/Core/Utils/WinInclude.h>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>

#include <cstring>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

namespace eacp::UDP::detail
{
namespace
{
// Raised to at least this, so a burst of large datagrams waits to be read.
constexpr auto minimumBufferSize = 256 * 1024;

struct SocketAddress
{
    sockaddr_storage storage {};
    int length = 0;
};

// Winsock must stay initialised for the whole life of any socket, so this is
// a process-lifetime singleton, as in TCP's backend.
void ensureWinsockInitialized()
{
    static auto started = []
    {
        auto data = WSADATA {};
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    (void) started;
}

[[noreturn]] void throwLastError(const std::string& context)
{
    throw Error(context + ": Winsock error " + std::to_string(WSAGetLastError()));
}

void growBuffer(SOCKET socket, int option)
{
    auto size = 0;
    auto length = (int) sizeof(size);

    if (::getsockopt(socket, SOL_SOCKET, option, (char*) &size, &length) == 0
        && size >= minimumBufferSize)
        return;

    ::setsockopt(socket,
                 SOL_SOCKET,
                 option,
                 (const char*) &minimumBufferSize,
                 sizeof(minimumBufferSize));
}

void enableOption(
    SOCKET socket, int level, int option, int value, const char* context)
{
    if (::setsockopt(socket, level, option, (const char*) &value, sizeof(value))
        == SOCKET_ERROR)
        throwLastError(context);
}

// Unlike POSIX, Winsock fails the next recvfrom on an unconnected socket with
// WSAECONNRESET when an earlier datagram drew a port-unreachable answer, which
// would let any peer that went away end a server's receive loop.
void ignorePortUnreachable(SOCKET socket)
{
    auto report = BOOL {FALSE};
    auto returned = DWORD {0};
    ::WSAIoctl(socket,
               SIO_UDP_CONNRESET,
               &report,
               sizeof(report),
               nullptr,
               0,
               &returned,
               nullptr,
               nullptr);
}

SocketAddress bindAddress(std::uint16_t port, const Options& options)
{
    auto address = SocketAddress {};
    auto any = options.bindTo == BindInterface::any;

    if (options.family == Family::ipv6)
    {
        auto& v6 = (sockaddr_in6&) address.storage;
        v6.sin6_family = AF_INET6;
        v6.sin6_addr = any ? in6addr_any : in6addr_loopback;
        v6.sin6_port = htons(port);
        address.length = sizeof(sockaddr_in6);
        return address;
    }

    auto& v4 = (sockaddr_in&) address.storage;
    v4.sin_family = AF_INET;
    v4.sin_addr.s_addr = htonl(any ? INADDR_ANY : INADDR_LOOPBACK);
    v4.sin_port = htons(port);
    address.length = sizeof(sockaddr_in);
    return address;
}

// An IPv4 destination for an IPv6 socket, as the ::ffff:a.b.c.d address the
// socket's dual stack carries it under.
SocketAddress mappedToIpv6(const sockaddr_in& v4)
{
    auto address = SocketAddress {};
    auto& v6 = (sockaddr_in6&) address.storage;
    v6.sin6_family = AF_INET6;
    v6.sin6_port = v4.sin_port;
    v6.sin6_addr.s6_addr[10] = 0xff;
    v6.sin6_addr.s6_addr[11] = 0xff;
    std::memcpy(&v6.sin6_addr.s6_addr[12], &v4.sin_addr, 4);
    address.length = sizeof(sockaddr_in6);
    return address;
}

SocketAddress resolve(const Address& address, Family family)
{
    auto hints = addrinfo {};
    hints.ai_family = family == Family::ipv4 ? AF_INET : AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = AI_NUMERICSERV;

    auto port = std::to_string(address.port);
    auto* host = address.host.empty() ? nullptr : address.host.c_str();
    addrinfo* resolved = nullptr;

    if (::getaddrinfo(host, port.c_str(), &hints, &resolved) != 0)
        throw Error("Couldn't resolve " + address.host + ": Winsock error "
                    + std::to_string(WSAGetLastError()));

    const addrinfo* chosen = resolved;

    for (auto* candidate = resolved; candidate != nullptr;
         candidate = candidate->ai_next)
    {
        if (family == Family::ipv6 && candidate->ai_family == AF_INET6)
        {
            chosen = candidate;
            break;
        }
    }

    auto result = SocketAddress {};

    if (family == Family::ipv6 && chosen->ai_family == AF_INET)
        result = mappedToIpv6(*(const sockaddr_in*) chosen->ai_addr);
    else
    {
        std::memcpy(&result.storage, chosen->ai_addr, chosen->ai_addrlen);
        result.length = (int) chosen->ai_addrlen;
    }

    ::freeaddrinfo(resolved);
    return result;
}

// An IPv4 sender heard on a dual-stack socket reads as its plain IPv4 address,
// which sendTo maps back.
Address toAddress(const sockaddr_storage& from)
{
    auto address = Address {};
    char host[INET6_ADDRSTRLEN] = {};

    if (from.ss_family == AF_INET6)
    {
        const auto& v6 = (const sockaddr_in6&) from;
        address.port = ntohs(v6.sin6_port);

        if (IN6_IS_ADDR_V4MAPPED(&v6.sin6_addr))
        {
            auto v4 = in_addr {};
            std::memcpy(&v4, &v6.sin6_addr.s6_addr[12], 4);
            ::inet_ntop(AF_INET, &v4, host, sizeof(host));
        }
        else
            ::inet_ntop(AF_INET6, &v6.sin6_addr, host, sizeof(host));
    }
    else
    {
        const auto& v4 = (const sockaddr_in&) from;
        address.port = ntohs(v4.sin_port);
        ::inet_ntop(AF_INET, &v4.sin_addr, host, sizeof(host));
    }

    address.host = host;
    return address;
}

// A port-unreachable answer to an earlier datagram, reported by whichever call
// comes next. UDP promises no delivery, so it is news about the past, not
// about this call: skip it.
bool isStalePeerRefusal(int error)
{
    return error == WSAECONNRESET || error == WSAECONNREFUSED;
}

template <typename Send>
void sendDatagram(Send&& sendOnce, std::size_t size)
{
    auto sent = sendOnce();

    if (sent == SOCKET_ERROR && isStalePeerRefusal(WSAGetLastError()))
        sent = sendOnce();

    if (sent == SOCKET_ERROR)
        throwLastError("send");

    if ((std::size_t) sent != size)
        throw Error("send: the datagram went out truncated");
}

timeval toTimeval(const Time::Deadline& deadline)
{
    auto remaining = deadline.remaining().count;
    auto tv = timeval {};
    tv.tv_sec = (long) (remaining / 1000);
    tv.tv_usec = (long) ((remaining % 1000) * 1000);
    return tv;
}
} // namespace

NativeSocket
    socketBind(std::uint16_t port, const Options& options, std::uint16_t& boundPort)
{
    ensureWinsockInitialized();

    auto ipv6 = options.family == Family::ipv6;
    auto sock = ::socket(ipv6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP);

    if (sock == INVALID_SOCKET)
        throwLastError("socket");

    try
    {
        // As in TCP's listener: SO_REUSEADDR would let a second socket take
        // a bound port here, and SO_EXCLUSIVEADDRUSE is what refuses it.
        enableOption(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1, "exclusive bind");

        if (ipv6)
            enableOption(sock, IPPROTO_IPV6, IPV6_V6ONLY, 0, "dual-stack socket");

        if (options.broadcast)
            enableOption(sock, SOL_SOCKET, SO_BROADCAST, 1, "broadcast");

        ignorePortUnreachable(sock);
        growBuffer(sock, SO_SNDBUF);
        growBuffer(sock, SO_RCVBUF);

        auto address = bindAddress(port, options);

        if (::bind(sock, (sockaddr*) &address.storage, address.length)
            == SOCKET_ERROR)
            throwLastError("bind");
    }
    catch (const Error&)
    {
        ::closesocket(sock);
        throw;
    }

    auto bound = sockaddr_storage {};
    auto length = (int) sizeof(bound);

    if (::getsockname(sock, (sockaddr*) &bound, &length) == 0)
        boundPort = toAddress(bound).port;

    return (NativeSocket) sock;
}

void socketClose(NativeSocket socket) noexcept
{
    if (socket != invalidSocket)
        ::closesocket((SOCKET) socket);
}

void socketConnect(NativeSocket socket, Family family, const Address& peer)
{
    auto target = resolve(peer, family);

    if (::connect((SOCKET) socket, (sockaddr*) &target.storage, target.length)
        == SOCKET_ERROR)
        throwLastError("connect");
}

void socketSendTo(NativeSocket socket,
                  Family family,
                  const Address& destination,
                  std::string_view bytes)
{
    auto target = resolve(destination, family);

    sendDatagram(
        [&]
        {
            return ::sendto((SOCKET) socket,
                            bytes.data(),
                            (int) bytes.size(),
                            0,
                            (const sockaddr*) &target.storage,
                            target.length);
        },
        bytes.size());
}

void socketSend(NativeSocket socket, std::string_view bytes)
{
    sendDatagram(
        [&] { return ::send((SOCKET) socket, bytes.data(), (int) bytes.size(), 0); },
        bytes.size());
}

int socketReceive(NativeSocket socket,
                  NativeSocket wakeOn,
                  Time::MS timeout,
                  char* buffer,
                  int length,
                  Address& sender)
{
    const auto sock = (SOCKET) socket;
    const auto forever = timeout.count <= 0;
    const auto deadline = Time::Deadline {timeout};
    const auto hasWaker = wakeOn != invalidSocket;

    for (;;)
    {
        auto readable = fd_set {};
        FD_ZERO(&readable);
        FD_SET(sock, &readable);

        if (hasWaker)
            FD_SET((SOCKET) wakeOn, &readable);

        auto tv = toTimeval(deadline);
        auto ready =
            ::select(0, &readable, nullptr, nullptr, forever ? nullptr : &tv);

        if (ready == SOCKET_ERROR)
            throwLastError("receive");

        if (hasWaker && FD_ISSET((SOCKET) wakeOn, &readable))
            throw Error("receive interrupted");

        if (ready == 0)
            throw TimeoutError("receive timed out");

        auto from = sockaddr_storage {};
        auto fromLength = (int) sizeof(from);
        auto received =
            ::recvfrom(sock, buffer, length, 0, (sockaddr*) &from, &fromLength);

        if (received != SOCKET_ERROR)
        {
            sender = toAddress(from);
            return received;
        }

        auto error = WSAGetLastError();
        auto retry = error == WSAEWOULDBLOCK || error == WSAEINTR
                     || isStalePeerRefusal(error);

        if (!retry)
            throwLastError("receive");
    }
}

} // namespace eacp::UDP::detail
