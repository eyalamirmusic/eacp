#pragma once

#include "../Common.h"

#include <array>
#include <optional>
#include <stdexcept>

namespace eacp::UDP
{

// Where a datagram goes, or came from. An empty host resolves to the loopback
// interface.
struct Address
{
    std::string host = "127.0.0.1";
    std::uint16_t port = 0;

    bool operator==(const Address&) const = default;
};

// Every failure - name resolution, a refused bind, an oversized datagram -
// surfaces as this one exception type, with a message ready to log or show.
struct Error : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

// A receive that ran past its timeout. Distinct from Error so "nothing
// arrived" can be told apart from "the socket broke".
struct TimeoutError : Error
{
    using Error::Error;
};

// One datagram, whole, and who sent it.
struct Datagram
{
    std::string bytes;
    Address sender;
};

// The largest payload a datagram can carry over IPv4; IPv6 allows a little
// more, but a payload this size fits both.
inline constexpr auto maxDatagramSize = 65507;

using Family = IPFamily;

// An address already looked up: what resolve() returns, and what sendTo()
// takes to send without asking the resolver again on every datagram. Plain
// bytes, so it compares and copies cheaply - a peer table can key on it.
//
// An IPv4 address heard on a dual-stack IPv6 socket reads as ipv4, as
// Datagram::sender does.
struct ResolvedAddress
{
    Family family = Family::ipv4;

    // Network byte order: the first 4 for ipv4, all 16 for ipv6.
    std::array<std::uint8_t, 16> bytes {};

    std::uint16_t port = 0;

    // The interface of an IPv6 link-local address; 0 for every other one.
    std::uint32_t scopeId = 0;

    // The numeric host and the port, as Datagram::sender spells them.
    [[nodiscard]] Address toAddress() const;

    bool operator==(const ResolvedAddress&) const = default;
};

// Looks up address.host (a name or a numeric address) once, for sendTo() to
// reuse. ipv4 asks for IPv4 addresses only; ipv6 for both kinds, which an
// ipv6 socket can reach either of. In the resolver's order, never empty:
// throws UDP::Error when nothing resolves.
Vector<ResolvedAddress> resolve(const Address& address,
                                Family family = Family::ipv4);

// What tryReceive() read into a buffer of the caller's: no allocation.
struct ReceivedDatagram
{
    std::size_t size = 0;
    ResolvedAddress sender;

    // The datagram was larger than the buffer: the first size bytes are in
    // it, the rest is lost.
    bool truncated = false;
};

struct Options
{
    // Pass BindInterface::any to hear other machines, which a host firewall
    // will want the user to approve.
    BindInterface bindTo = BindInterface::loopback;

    // One local address to bind to instead, such as a LAN address from
    // NetworkInterfaces::list(): a numeric address or a host name, of the
    // socket's family (an ipv6 socket takes an IPv4 one too). Overrides bindTo
    // when not empty; one this machine does not have fails the bind.
    std::string bindAddress {};

    // An ipv6 socket bound to any also hears IPv4 senders, reported by their
    // plain IPv4 address.
    Family family = Family::ipv4;

    // Lets sendTo reach a broadcast address such as 255.255.255.255.
    bool broadcast = false;

    // How long each receive() may block before a TimeoutError. Zero or
    // negative waits forever, which is what a server waiting for datagrams
    // wants.
    Time::MS receiveTimeout {};
};

// A bound UDP socket: sends datagrams to any address and receives them from
// any sender.
//
// Move-only RAII, like TCP::Connection: if you are holding a Socket it is
// bound. bind() either yields an open socket or throws; the destructor closes.
// One thread may send while another receives.
class Socket
{
public:
    // Binds port, or throws UDP::Error. Port 0 asks the OS for an ephemeral
    // port - read it back from port() afterwards.
    static Socket bind(std::uint16_t port = 0, Options options = {});

    ~Socket();

    Socket(Socket&&) noexcept;
    Socket& operator=(Socket&&) noexcept;

    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    [[nodiscard]] bool isOpen() const;
    void close();

    // The actually-bound port, resolved even when bind(0) was used.
    [[nodiscard]] std::uint16_t port() const;

    // The actually-bound address and port: 0.0.0.0 (or ::) when bound to any.
    [[nodiscard]] Address localAddress() const;

    [[nodiscard]] Family family() const;

    // Makes peer the default destination for send(), and the only sender
    // receive() hears from. Throws if peer does not resolve.
    void connect(const Address& peer);

    // Sends bytes as one datagram, or throws: a datagram is never split. An
    // empty one is a datagram too.
    void sendTo(const Address& destination, std::string_view bytes);

    // The same, to an address resolve() already looked up. An ipv4 socket
    // throws for an IPv6 destination.
    void sendTo(const ResolvedAddress& destination, std::string_view bytes);

    // Sends to the peer given to connect(); throws if there is none.
    void send(std::string_view bytes);

    // Blocks for the next datagram, up to the receive timeout, which throws
    // TimeoutError.
    Datagram receive();

    // The next datagram if one is already waiting, else nullopt at once: never
    // blocks, and no datagram is no exception - what a loop polling every
    // tick wants. Throws Error only when the socket breaks. Ignores interrupt()
    // and the receive timeout, having nothing to wait for.
    std::optional<Datagram> tryReceive();

    // The same into the caller's buffer, which a datagram larger than it is
    // truncated to (see ReceivedDatagram::truncated).
    std::optional<ReceivedDatagram> tryReceive(Span<char> buffer);

    // Re-arms the timeout each later receive() obeys.
    void setReceiveTimeout(Time::MS timeout);

    // Wakes a receive blocked on this socket in another thread with an Error,
    // and ends every later one the same way. Sending still works. Safe from
    // any thread while the socket is open; close() is not, so interrupt, join,
    // close.
    void interrupt();

private:
    Socket();

    struct Impl;
    OwningPointer<Impl> impl;
};

} // namespace eacp::UDP
