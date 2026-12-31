#pragma once

#include "DBusMessage-Linux.h"

namespace eacp::Graphics::DBus
{
// Main thread only. Every call is a no-op while unconnected, and it does not
// reconnect once the bus is gone.
class SessionBus
{
public:
    // Given each method call and signal; returns whether it was handled. Must
    // not destroy the SessionBus: defer application code with callAsync.
    using Handler = std::function<bool(Message&)>;

    SessionBus();
    ~SessionBus();

    SessionBus(const SessionBus&) = delete;
    SessionBus& operator=(const SessionBus&) = delete;

    // False without libdbus or a session bus. Blocks until the bus answers, up
    // to 25 seconds.
    bool connect(Handler handler);
    bool isConnected() const;

    // Such as ":1.42"; empty while unconnected.
    std::string getUniqueName() const;

    void send(Message& message);

    // `rule` is a D-Bus match rule.
    void addMatch(const std::string& rule);

private:
    struct State;
    std::shared_ptr<State> state;
};
} // namespace eacp::Graphics::DBus
