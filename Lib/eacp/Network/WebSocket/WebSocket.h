#pragma once

#include "../Common.h"

#include <map>

namespace eacp::WebSocket
{

enum class MessageType
{
    text,
    binary,
};

struct Message
{
    std::string data;
    MessageType type = MessageType::text;
};

// RFC 6455 §7.4: 1000 normal, 1005 no status received, 1006 abnormal closure
struct CloseStatus
{
    int code = 1005;
    std::string reason;
};

enum class State
{
    connecting,
    open,
    closing,
    closed,
};

// On the web a connection given headers fails; other limits in Docs/Web.md.
struct Options
{
    std::map<std::string, std::string> headers;
    Vector<std::string> protocols;
    Time::MS connectTimeout {15000};

    // A peer silent this long after close() is dropped with 1006.
    Time::MS closeTimeout {5000};
    int maxMessageSize = 64 * 1024 * 1024;
};

// On the message thread, never inside a Connection call or after it is
// destroyed. onError comes at most once, followed by onClose with 1006.
struct Callbacks
{
    std::function<void(const std::string& protocol)> onOpen =
        [](const std::string&) {};
    std::function<void(const Message&)> onMessage = [](const Message&) {};
    std::function<void(const CloseStatus&)> onClose = [](const CloseStatus&) {};
    std::function<void(const std::string& error)> onError =
        [](const std::string&) {};
};

// Message thread only. Constructing one starts the handshake.
class Connection
{
public:
    Connection(const std::string& url,
               Callbacks callbacks,
               const Options& options = {});
    ~Connection();

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    // False on a libcurl without WebSocket; a Connection there fails via onError.
    static bool isSupported();

    // Dropped unless open.
    void send(std::string_view text);
    void sendBinary(std::string_view bytes);

    // Before open, abandons the attempt: onClose with 1006 and no onError.
    void close(int code = 1000, std::string_view reason = {});

    [[nodiscard]] State state() const;
    [[nodiscard]] const std::string& url() const;

    // The subprotocol the server picked, empty until open.
    [[nodiscard]] const std::string& protocol() const;

private:
    struct Impl;
    OwningPointer<Impl> impl;
};

} // namespace eacp::WebSocket
