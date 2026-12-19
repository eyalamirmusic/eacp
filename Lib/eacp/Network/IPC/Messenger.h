#pragma once

#include "Channel.h"

namespace eacp::IPC
{

// Main thread only, except send(). Callbacks run on the main thread; assign
// them right after construction.
class Messenger
{
public:
    // onConnected fires when the peer answers, onDisconnected if nobody
    // answered before timeout.
    explicit Messenger(std::string_view name, Time::MS timeout = Time::MS {5000});

    // Drops deliveries that have not run yet.
    ~Messenger();

    Messenger(const Messenger&) = delete;
    Messenger& operator=(const Messenger&) = delete;
    Messenger(Messenger&&) = delete;
    Messenger& operator=(Messenger&&) = delete;

    [[nodiscard]] bool isConnected() const;

    // Any thread. Dropped while not connected; blocks while the peer's buffers
    // are full.
    void send(const std::string& message);

    // Never fires on a session handed to MessageServer::onClient.
    Callback onConnected = [] {};

    std::function<void(std::string)> onMessage = [](std::string) {};

    // Fires at most once.
    Callback onDisconnected = [] {};

private:
    friend class MessageServer;

    explicit Messenger(Channel connectedChannel);

    void begin();
    [[nodiscard]] bool finished() const;

    void work();
    bool dial();
    void readUntilGone();
    void notifyMain(Callback callback);

    struct Impl;
    std::shared_ptr<Impl> impl;
};

// Main thread only. Owns its sessions: each stays valid until its
// onDisconnected has fired, and none outlives the server.
class MessageServer
{
public:
    // Throws IPC::Error when another live server holds name.
    explicit MessageServer(std::string_view name);

    ~MessageServer();

    MessageServer(const MessageServer&) = delete;
    MessageServer& operator=(const MessageServer&) = delete;
    MessageServer(MessageServer&&) = delete;
    MessageServer& operator=(MessageServer&&) = delete;

    // Wire the session's callbacks here; none fires before this returns.
    std::function<void(Messenger&)> onClient = [](Messenger&) {};

private:
    void acceptLoop();

    struct Impl;
    std::shared_ptr<Impl> impl;
};

} // namespace eacp::IPC
