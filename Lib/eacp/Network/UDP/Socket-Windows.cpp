#include "SocketInternal.h"

#include <eacp/Core/Utils/WinInclude.h>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>

#include <algorithm>
#include <climits>
#include <cstring>

#include "AddressInternal.h"

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

namespace eacp::UDP::detail
{
namespace
{
// Raised to at least this, so a burst of large datagrams waits to be read.
constexpr auto minimumBufferSize = 256 * 1024;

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

SocketAddress resolveFor(const Address& address, Family family)
{
    return toSocketAddress(preferredFor(UDP::resolve(address, family), family),
                           family);
}

SocketAddress bindAddress(std::uint16_t port, const Options& options)
{
    if (!options.bindAddress.empty())
        return resolveFor({options.bindAddress, port}, options.family);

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

void sendDatagramTo(SOCKET sock, const SocketAddress& target, std::string_view bytes)
{
    sendDatagram(
        [&]
        {
            return ::sendto(sock,
                            bytes.data(),
                            (int) bytes.size(),
                            0,
                            (const sockaddr*) &target.storage,
                            target.length);
        },
        bytes.size());
}

timeval toTimeval(const Time::Deadline& deadline)
{
    auto remaining = deadline.remaining().count;
    auto tv = timeval {};
    tv.tv_sec = (long) (remaining / 1000);
    tv.tv_usec = (long) ((remaining % 1000) * 1000);
    return tv;
}

bool isReadableNow(SOCKET sock)
{
    auto readable = fd_set {};
    FD_ZERO(&readable);
    FD_SET(sock, &readable);

    auto immediately = timeval {};
    auto ready = ::select(0, &readable, nullptr, nullptr, &immediately);

    if (ready == SOCKET_ERROR)
        throwLastError("receive");

    return ready > 0;
}
} // namespace

NativeSocket
    socketBind(std::uint16_t port, const Options& options, Address& boundAddress)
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
        boundAddress = formatAddress(toResolved(bound));

    return (NativeSocket) sock;
}

void socketClose(NativeSocket socket) noexcept
{
    if (socket != invalidSocket)
        ::closesocket((SOCKET) socket);
}

void socketConnect(NativeSocket socket, Family family, const Address& peer)
{
    auto target = resolveFor(peer, family);

    if (::connect((SOCKET) socket, (sockaddr*) &target.storage, target.length)
        == SOCKET_ERROR)
        throwLastError("connect");
}

void socketSendTo(NativeSocket socket,
                  Family family,
                  const Address& destination,
                  std::string_view bytes)
{
    sendDatagramTo((SOCKET) socket, resolveFor(destination, family), bytes);
}

void socketSendTo(NativeSocket socket,
                  Family family,
                  const ResolvedAddress& destination,
                  std::string_view bytes)
{
    sendDatagramTo((SOCKET) socket, toSocketAddress(destination, family), bytes);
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
            sender = formatAddress(toResolved(from));
            return received;
        }

        auto error = WSAGetLastError();
        auto retry = error == WSAEWOULDBLOCK || error == WSAEINTR
                     || isStalePeerRefusal(error);

        if (!retry)
            throwLastError("receive");
    }
}

// Winsock has no MSG_DONTWAIT, and making the socket non-blocking would change
// what a concurrent send does, so a zero-timeout select asks first.
std::optional<ReceivedDatagram>
    socketTryReceive(NativeSocket socket, char* buffer, std::size_t length)
{
    const auto sock = (SOCKET) socket;
    const auto capacity = (int) std::min(length, (std::size_t) INT_MAX);

    while (isReadableNow(sock))
    {
        auto from = sockaddr_storage {};
        auto fromLength = (int) sizeof(from);
        auto received =
            ::recvfrom(sock, buffer, capacity, 0, (sockaddr*) &from, &fromLength);

        if (received != SOCKET_ERROR)
            return ReceivedDatagram {
                .size = (std::size_t) received,
                .sender = toResolved(from),
            };

        auto error = WSAGetLastError();

        if (error == WSAEMSGSIZE)
            return ReceivedDatagram {
                .size = (std::size_t) capacity,
                .sender = toResolved(from),
                .truncated = true,
            };

        if (error == WSAEWOULDBLOCK)
            return std::nullopt;

        if (error != WSAEINTR && !isStalePeerRefusal(error))
            throwLastError("receive");
    }

    return std::nullopt;
}

} // namespace eacp::UDP::detail

namespace eacp::UDP
{

Vector<ResolvedAddress> resolve(const Address& address, Family family)
{
    detail::ensureWinsockInitialized();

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

    auto found = Vector<ResolvedAddress> {};

    for (auto* candidate = resolved; candidate != nullptr;
         candidate = candidate->ai_next)
    {
        if (candidate->ai_family == AF_INET || candidate->ai_family == AF_INET6)
            found.addIfNotThere(detail::toResolved(candidate->ai_addr));
    }

    ::freeaddrinfo(resolved);

    if (found.empty())
        throw Error("Couldn't resolve " + address.host + ": no IP address");

    return found;
}

Address ResolvedAddress::toAddress() const
{
    return detail::formatAddress(*this);
}

} // namespace eacp::UDP
