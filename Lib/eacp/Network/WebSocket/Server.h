#pragma once

#include "WebSocket.h"

#include <cstdint>

namespace eacp::WebSocket
{

using ClientId = std::uint64_t;

struct Handshake
{
    std::string path;
    std::map<std::string, std::string> headers;
    std::string protocol;
    std::string peerHost;
};

struct ServerOptions
{
    BindInterface bindTo = BindInterface::loopback;

    // The client's first offer found here is selected; none when empty.
    Vector<std::string> protocols;
    int maxMessageSize = 64 * 1024 * 1024;
    Time::MS closeTimeout {5000};
};

// On the message thread, never inside a Server call or after it is destroyed.
// An id is valid from onConnect to onDisconnect. onError is the listener
// failing: connected clients are unaffected.
struct ServerCallbacks
{
    std::function<void(ClientId, const Handshake&)> onConnect =
        [](ClientId, const Handshake&) {};
    std::function<void(ClientId, const Message&)> onMessage = [](ClientId,
                                                                 const Message&) {};
    std::function<void(ClientId, const CloseStatus&)> onDisconnect =
        [](ClientId, const CloseStatus&) {};
    std::function<void(const std::string& error)> onError =
        [](const std::string&) {};
};

// Message thread only. stop() and the destructor close every client with 1001.
class Server
{
public:
    Server(ServerCallbacks callbacks, ServerOptions options = {});
    ~Server();

    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // Port 0 picks an ephemeral one; false when the port cannot be bound.
    bool listen(std::uint16_t port);
    void stop();

    [[nodiscard]] bool isListening() const;
    [[nodiscard]] std::uint16_t boundPort() const;
    [[nodiscard]] int clientCount() const;

    // Dropped for an id that is not connected.
    void send(ClientId client, std::string_view text);
    void sendBinary(ClientId client, std::string_view bytes);
    void broadcast(std::string_view text);
    void close(ClientId client, int code = 1000, std::string_view reason = {});

private:
    struct Impl;
    OwningPointer<Impl> impl;
};

} // namespace eacp::WebSocket
