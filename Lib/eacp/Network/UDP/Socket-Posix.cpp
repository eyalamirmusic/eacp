#include "SocketInternal.h"
#include "../Common-Posix.h"

#include <eacp/Core/Utils/UniqueFd.h>

#include <algorithm>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/uio.h>

#include "AddressInternal.h"

namespace eacp::UDP
{

Vector<ResolvedAddress> resolve(const Address& address, Family family)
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

namespace eacp::UDP::detail
{
namespace
{
// Raised to at least this, so a datagram of maxDatagramSize can be sent (macOS
// starts the send buffer at 9 KiB) and a burst of them waits to be read.
constexpr auto minimumBufferSize = 256 * 1024;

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

void sendDatagramTo(int fd, const SocketAddress& target, std::string_view bytes)
{
    sendDatagram(
        [&]
        {
            return ::sendto(fd,
                            bytes.data(),
                            bytes.size(),
                            0,
                            (const sockaddr*) &target.storage,
                            (socklen_t) target.length);
        },
        bytes.size());
}

int waitMilliseconds(const Time::Deadline& deadline, bool forever)
{
    constexpr auto longestWait = std::int64_t {1} << 30;
    return forever ? -1 : (int) std::min(deadline.remaining().count, longestWait);
}
} // namespace

NativeSocket
    socketBind(std::uint16_t port, const Options& options, Address& boundAddress)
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

    if (::bind(fd, (sockaddr*) &address.storage, (socklen_t) address.length) < 0)
        throwErrno("bind");

    auto bound = sockaddr_storage {};
    auto length = (socklen_t) sizeof(bound);

    if (::getsockname(fd, (sockaddr*) &bound, &length) == 0)
        boundAddress = formatAddress(toResolved(bound));

    return (NativeSocket) owned.release();
}

void socketClose(NativeSocket socket) noexcept
{
    if (socket != invalidSocket)
        ::close((int) socket);
}

void socketConnect(NativeSocket socket, Family family, const Address& peer)
{
    auto target = resolveFor(peer, family);

    if (::connect(
            (int) socket, (sockaddr*) &target.storage, (socklen_t) target.length)
        < 0)
        throwErrno("connect");
}

void socketSendTo(NativeSocket socket,
                  Family family,
                  const Address& destination,
                  std::string_view bytes)
{
    sendDatagramTo((int) socket, resolveFor(destination, family), bytes);
}

void socketSendTo(NativeSocket socket,
                  Family family,
                  const ResolvedAddress& destination,
                  std::string_view bytes)
{
    sendDatagramTo((int) socket, toSocketAddress(destination, family), bytes);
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
            sender = formatAddress(toResolved(from));
            return (int) received;
        }

        auto retry = errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR
                     || isStalePeerRefusal();

        if (!retry)
            throwErrno("receive");
    }
}

std::optional<ReceivedDatagram>
    socketTryReceive(NativeSocket socket, char* buffer, std::size_t length)
{
    for (;;)
    {
        auto from = sockaddr_storage {};
        auto part = iovec {buffer, length};
        auto message = msghdr {};
        message.msg_name = &from;
        message.msg_namelen = (socklen_t) sizeof(from);
        message.msg_iov = &part;
        message.msg_iovlen = 1;

        auto received = ::recvmsg((int) socket, &message, MSG_DONTWAIT);

        if (received >= 0)
            return ReceivedDatagram {
                .size = std::min((std::size_t) received, length),
                .sender = toResolved(from),
                .truncated = (message.msg_flags & MSG_TRUNC) != 0,
            };

        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return std::nullopt;

        if (errno != EINTR && !isStalePeerRefusal())
            throwErrno("receive");
    }
}

} // namespace eacp::UDP::detail
