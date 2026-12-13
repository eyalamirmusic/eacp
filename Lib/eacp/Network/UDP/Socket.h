#pragma once

#include "../Common.h"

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

enum class Family
{
    ipv4,
    ipv6,
};

struct Options
{
    // Pass BindInterface::any to hear other machines, which a host firewall
    // will want the user to approve.
    BindInterface bindTo = BindInterface::loopback;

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

    [[nodiscard]] Family family() const;

    // Makes peer the default destination for send(), and the only sender
    // receive() hears from. Throws if peer does not resolve.
    void connect(const Address& peer);

    // Sends bytes as one datagram, or throws: a datagram is never split. An
    // empty one is a datagram too.
    void sendTo(const Address& destination, std::string_view bytes);

    // Sends to the peer given to connect(); throws if there is none.
    void send(std::string_view bytes);

    // Blocks for the next datagram, up to the receive timeout, which throws
    // TimeoutError.
    Datagram receive();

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
