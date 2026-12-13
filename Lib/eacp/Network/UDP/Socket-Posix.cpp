#include "SocketInternal.h"
#include "../Common-Posix.h"

#include <eacp/Core/Utils/UniqueFd.h>

#include <algorithm>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>

namespace eacp::UDP::detail
{
namespace
{
// Raised to at least this, so a datagram of maxDatagramSize can be sent (macOS
// starts the send buffer at 9 KiB) and a burst of them waits to be read.
constexpr auto minimumBufferSize = 256 * 1024;

struct SocketAddress
{
    sockaddr_storage storage {};
    socklen_t length = 0;
};

[[noreturn]] void throwErrno(const std::string& context)
{
    throw Error(context + ": " + std::strerror(errno));
}

void growBuffer(int fd, int option)
{
    auto size = 0;
    auto length = (socklen_t) sizeof(size);

    if (::getsockopt(fd, SOL_SOCKET, option, &size, &length) == 0
        && size >= minimumBufferSize)
        return;

    ::setsockopt(fd, SOL_SOCKET, option, &minimumBufferSize, sizeof(int));
}

void enableOption(int fd, int level, int option, int value, const char* context)
{
    if (::setsockopt(fd, level, option, &value, sizeof(value)) < 0)
        throwErrno(context);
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
    auto rc = ::getaddrinfo(host, port.c_str(), &hints, &resolved);

    if (rc != 0)
        throw Error("Couldn't resolve " + address.host + ": " + ::gai_strerror(rc));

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
        result.length = (socklen_t) chosen->ai_addrlen;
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

// A port-unreachable answer to an earlier datagram is queued on the socket and
// fails whichever call comes next. UDP promises no delivery, so it is news
// about the past, not about this call: skip it.
bool isStalePeerRefusal()
{
    return errno == ECONNREFUSED;
}

template <typename Send>
void sendDatagram(Send&& sendOnce, std::size_t size)
{
    auto sent = Posix::retryOnEintr(sendOnce);

    if (sent < 0 && isStalePeerRefusal())
        sent = Posix::retryOnEintr(sendOnce);

    if (sent < 0)
        throwErrno("send");

    if ((std::size_t) sent != size)
        throw Error("send: the datagram went out truncated");
}

int waitMilliseconds(const Time::Deadline& deadline, bool forever)
{
    constexpr auto longestWait = std::int64_t {1} << 30;
    return forever ? -1 : (int) std::min(deadline.remaining().count, longestWait);
}
} // namespace

NativeSocket
    socketBind(std::uint16_t port, const Options& options, std::uint16_t& boundPort)
{
    auto ipv6 = options.family == Family::ipv6;
    auto owned =
        Posix::UniqueFd {::socket(ipv6 ? AF_INET6 : AF_INET, SOCK_DGRAM, 0)};

    if (!owned)
        throwErrno("socket");

    const auto fd = owned.get();
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);

    if (ipv6)
        enableOption(fd, IPPROTO_IPV6, IPV6_V6ONLY, 0, "dual-stack socket");

    if (options.broadcast)
        enableOption(fd, SOL_SOCKET, SO_BROADCAST, 1, "broadcast");

    growBuffer(fd, SO_SNDBUF);
    growBuffer(fd, SO_RCVBUF);

    auto address = bindAddress(port, options);

    if (::bind(fd, (sockaddr*) &address.storage, address.length) < 0)
        throwErrno("bind");

    auto bound = sockaddr_storage {};
    auto length = (socklen_t) sizeof(bound);

    if (::getsockname(fd, (sockaddr*) &bound, &length) == 0)
        boundPort = toAddress(bound).port;

    return (NativeSocket) owned.release();
}

void socketClose(NativeSocket socket) noexcept
{
    if (socket != invalidSocket)
        ::close((int) socket);
}

void socketConnect(NativeSocket socket, Family family, const Address& peer)
{
    auto target = resolve(peer, family);

    if (::connect((int) socket, (sockaddr*) &target.storage, target.length) < 0)
        throwErrno("connect");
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
            return ::sendto((int) socket,
                            bytes.data(),
                            bytes.size(),
                            0,
                            (const sockaddr*) &target.storage,
                            target.length);
        },
        bytes.size());
}

void socketSend(NativeSocket socket, std::string_view bytes)
{
    sendDatagram([&] { return ::send((int) socket, bytes.data(), bytes.size(), 0); },
                 bytes.size());
}

int socketReceive(NativeSocket socket,
                  NativeSocket wakeOn,
                  Time::MS timeout,
                  char* buffer,
                  int length,
                  Address& sender)
{
    const auto fd = (int) socket;
    const auto forever = timeout.count <= 0;
    const auto deadline = Time::Deadline {timeout};

    for (;;)
    {
        pollfd watched[] = {{fd, POLLIN, 0}, {(int) wakeOn, POLLIN, 0}};
        auto ready = ::poll(watched, 2, waitMilliseconds(deadline, forever));

        if (ready < 0)
        {
            if (errno == EINTR)
                continue;

            throwErrno("receive");
        }

        if (watched[1].revents != 0)
            throw Error("receive interrupted");

        if (ready == 0)
            throw TimeoutError("receive timed out");

        if ((watched[0].revents & POLLNVAL) != 0)
            throw Error("receive on a closed UDP socket");

        auto from = sockaddr_storage {};
        auto fromLength = (socklen_t) sizeof(from);
        auto received = ::recvfrom(fd,
                                   buffer,
                                   (std::size_t) length,
                                   MSG_DONTWAIT,
                                   (sockaddr*) &from,
                                   &fromLength);

        if (received >= 0)
        {
            sender = toAddress(from);
            return (int) received;
        }

        auto retry = errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR
                     || isStalePeerRefusal();

        if (!retry)
            throwErrno("receive");
    }
}

} // namespace eacp::UDP::detail
