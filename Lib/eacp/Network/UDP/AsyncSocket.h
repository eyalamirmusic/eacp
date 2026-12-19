#pragma once

#include "Socket.h"

#include <functional>
#include <memory>

namespace eacp::UDP
{

// Construct, assign the callbacks and destroy on the main thread; callbacks
// run there. sendTo() and send() are safe from any thread.
class AsyncSocket
{
public:
    // options.receiveTimeout is ignored.
    explicit AsyncSocket(std::uint16_t port = 0, Options options = {});

    // Clears the socket's receive timeout.
    explicit AsyncSocket(Socket bound);

    // Deliveries not yet run are dropped.
    ~AsyncSocket();

    AsyncSocket(const AsyncSocket&) = delete;
    AsyncSocket& operator=(const AsyncSocket&) = delete;
    AsyncSocket(AsyncSocket&&) = delete;
    AsyncSocket& operator=(AsyncSocket&&) = delete;

    [[nodiscard]] std::uint16_t port() const;

    // False after onError.
    [[nodiscard]] bool isReceiving() const;

    // Call before traffic starts.
    void connect(const Address& peer);

    void sendTo(const Address& destination, std::string_view bytes);
    void sendTo(const ResolvedAddress& destination, std::string_view bytes);
    void send(std::string_view bytes);

    std::function<void(Datagram)> onDatagram = [](Datagram) {};

    // At most once, never during destruction; nothing arrives after it.
    std::function<void(const std::string&)> onError = [](const std::string&) {};

private:
    void readUntilStopped();
    void notifyMain(Callback callback);

    struct Impl;
    std::shared_ptr<Impl> impl;
};

} // namespace eacp::UDP
