#pragma once

#include "Socket.h"

#include <functional>
#include <memory>

namespace eacp::UDP
{

// A bound UDP socket for app code: where a Socket is blocking calls and a
// manual reader thread, an AsyncSocket owns its reader thread and delivers
// every datagram on the main thread, as IPC::Messenger does for a Channel.
//
// sendTo() and send() are safe from any thread. The destructor wakes the
// blocked read and joins, so teardown needs no sentinel datagram.
//
// An AsyncSocket lives on the main thread: construct it there, assign the
// callbacks right after construction (nothing is delivered before the event
// loop gets to tick), and destroy it there. Deliveries always read the
// callbacks' current values.
class AsyncSocket
{
public:
    // Binds port (0 picks an ephemeral one), or throws UDP::Error, and starts
    // listening. options.receiveTimeout is ignored: the reader waits forever.
    explicit AsyncSocket(std::uint16_t port = 0, Options options = {});

    // Takes over a socket already bound, clearing its receive timeout.
    explicit AsyncSocket(Socket bound);

    // Interrupts the reader, joins it and closes the socket. Deliveries that
    // have not run yet are dropped, never fired late.
    ~AsyncSocket();

    AsyncSocket(const AsyncSocket&) = delete;
    AsyncSocket& operator=(const AsyncSocket&) = delete;
    AsyncSocket(AsyncSocket&&) = delete;
    AsyncSocket& operator=(AsyncSocket&&) = delete;

    [[nodiscard]] std::uint16_t port() const;

    // False once the reader has stopped on an error (after onError).
    [[nodiscard]] bool isReceiving() const;

    // As Socket::connect: the default destination for send(), and the only
    // sender heard from. Call it before traffic starts.
    void connect(const Address& peer);

    void sendTo(const Address& destination, std::string_view bytes);
    void sendTo(const ResolvedAddress& destination, std::string_view bytes);
    void send(std::string_view bytes);

    // A datagram arrived, handed over by value so a receiver can move the
    // bytes out.
    std::function<void(Datagram)> onDatagram = [](Datagram) {};

    // The socket broke and the reader stopped; nothing more will arrive.
    // Fires at most once, never for the destructor's own teardown.
    std::function<void(const std::string&)> onError = [](const std::string&) {};

private:
    void readUntilStopped();
    void notifyMain(Callback callback);

    struct Impl;
    std::shared_ptr<Impl> impl;
};

} // namespace eacp::UDP
