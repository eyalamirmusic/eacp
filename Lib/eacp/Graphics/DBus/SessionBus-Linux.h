#pragma once

#include "DBusMessage-Linux.h"

namespace eacp::Graphics::DBus
{
// A connection of its own to the user's session bus, driven by the event loop.
// Main thread only. Without libdbus or a session bus it stays unconnected and
// every call does nothing; it does not reconnect once the bus is gone.
class SessionBus
{
public:
    // Given each method call and signal; returns whether it was dealt with. A
    // method call nobody deals with gets libdbus's own error reply. It must
    // not destroy the SessionBus: defer application code with callAsync.
    using Handler = std::function<bool(Message&)>;

    SessionBus();
    ~SessionBus();

    SessionBus(const SessionBus&) = delete;
    SessionBus& operator=(const SessionBus&) = delete;

    bool connect(Handler handler);
    bool isConnected() const;

    // The ":1.42" the bus gave this connection.
    std::string getUniqueName() const;

    void send(Message& message);

    // Asks the bus for the signals `rule` selects.
    void addMatch(const std::string& rule);

private:
    struct State;
    std::shared_ptr<State> state;
};
} // namespace eacp::Graphics::DBus
