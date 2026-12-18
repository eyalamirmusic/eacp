#pragma once

#include "../Common.h"

#include <stdexcept>

namespace eacp::TCP
{

// Where to dial. An empty host resolves to the loopback interface.
struct Address
{
    std::string host = "127.0.0.1";
    std::uint16_t port = 0;
};

// io bounds one send or receive. Zero or negative means no timeout.
struct Timeouts
{
    Time::MS connect {15000};
    Time::MS io {20000};
};

struct Error : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

struct TimeoutError : Error
{
    using Error::Error;
};

// Move-only; an open stream until close() or destruction.
class Connection
{
public:
    static Connection connect(Address address, Timeouts timeouts = {});

    // Takes ownership of a connected fd or SOCKET.
    static Connection adopt(std::intptr_t nativeSocket, Address peer);

    ~Connection();

    Connection(Connection&&) noexcept;
    Connection& operator=(Connection&&) noexcept;

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    [[nodiscard]] bool isOpen() const;
    void close();

    // Ends a blocked and every later send or receive. Any thread; close()
    // is not, so interrupt, join, then close.
    void interrupt();

    [[nodiscard]] const Address& address() const;

    void setIoTimeout(Time::MS timeout);

    void sendSmallWritesWithoutDelay();

    void send(std::string_view bytes);

    // Consumes the delimiter, not returned. Throws if the peer closes first.
    std::string receiveUntil(char delimiter);

    // receiveUntil('\n') with a trailing '\r' trimmed.
    std::string receiveLine();

    // One read, up to maxBytes; empty when the peer closed cleanly.
    std::string receive(int maxBytes = 4096);

private:
    Connection();

    struct Impl;
    OwningPointer<Impl> impl;
};

} // namespace eacp::TCP
