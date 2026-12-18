#pragma once

#include "../Common.h"

#include <array>
#include <optional>
#include <stdexcept>

namespace eacp::UDP
{

// An empty host resolves to loopback.
struct Address
{
    std::string host = "127.0.0.1";
    std::uint16_t port = 0;

    bool operator==(const Address&) const = default;
};

struct Error : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

struct TimeoutError : Error
{
    using Error::Error;
};

struct Datagram
{
    std::string bytes;
    Address sender;
};

// Fits both IPv4 and IPv6.
inline constexpr auto maxDatagramSize = 65507;

using Family = IPFamily;

// An IPv4 sender on a dual-stack IPv6 socket reads as ipv4.
struct ResolvedAddress
{
    Family family = Family::ipv4;

    // Network byte order: the first 4 for ipv4, all 16 for ipv6.
    std::array<std::uint8_t, 16> bytes {};

    std::uint16_t port = 0;

    // Nonzero only for an IPv6 link-local address.
    std::uint32_t scopeId = 0;

    [[nodiscard]] Address toAddress() const;

    bool operator==(const ResolvedAddress&) const = default;
};

// ipv4 resolves IPv4 only; ipv6 resolves both. Throws when nothing resolves.
Vector<ResolvedAddress> resolve(const Address& address,
                                Family family = Family::ipv4);

struct ReceivedDatagram
{
    std::size_t size = 0;
    ResolvedAddress sender;

    // The datagram's tail past the buffer is lost.
    bool truncated = false;
};

struct Options
{
    BindInterface bindTo = BindInterface::loopback;

    // A numeric address or host name of this machine; overrides bindTo when
    // not empty.
    std::string bindAddress {};

    // An ipv6 socket bound to any also hears IPv4 senders.
    Family family = Family::ipv4;

    bool broadcast = false;

    // Zero or negative waits forever.
    Time::MS receiveTimeout {};
};

// Move-only; bound until close() or destruction. One thread may send while
// another receives.
class Socket
{
public:
    // Port 0 picks an ephemeral port; read it from port().
    static Socket bind(std::uint16_t port = 0, Options options = {});

    ~Socket();

    Socket(Socket&&) noexcept;
    Socket& operator=(Socket&&) noexcept;

    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    [[nodiscard]] bool isOpen() const;
    void close();

    [[nodiscard]] std::uint16_t port() const;

    // 0.0.0.0 (or ::) when bound to any.
    [[nodiscard]] Address localAddress() const;

    [[nodiscard]] Family family() const;

    // The default destination for send(), and the only sender heard from.
    void connect(const Address& peer);

    // One datagram, never split; an empty one is sent too.
    void sendTo(const Address& destination, std::string_view bytes);

    // An ipv4 socket throws for an IPv6 destination.
    void sendTo(const ResolvedAddress& destination, std::string_view bytes);

    // Throws without a connect() peer.
    void send(std::string_view bytes);

    // Throws TimeoutError past the receive timeout.
    Datagram receive();

    // Never blocks; nullopt when nothing is waiting. Ignores interrupt() and
    // the receive timeout.
    std::optional<Datagram> tryReceive();

    // Allocates nothing.
    std::optional<ReceivedDatagram> tryReceive(Span<char> buffer);

    void setReceiveTimeout(Time::MS timeout);

    // Makes a blocked and every later receive throw; sending still works.
    // Any thread; close() is not, so interrupt, join, then close.
    void interrupt();

private:
    Socket();

    struct Impl;
    OwningPointer<Impl> impl;
};

} // namespace eacp::UDP
