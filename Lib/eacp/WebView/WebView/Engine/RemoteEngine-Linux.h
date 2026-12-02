#pragma once

#include "Engine.h"

#include <memory>

namespace eacp::Graphics::WebEngine
{
// An Engine in another process: every command is written to `socket` as a
// frame, and every frame read back from it is an event. The socket is one end
// of a socketpair(AF_UNIX, SOCK_STREAM) whose other end the helper holds;
// a socket rather than a pipe pair because a write to a peer that died must be
// an error and not a SIGPIPE (MSG_NOSIGNAL).
//
// Owns the descriptor and closes it. Writes never block the loop: what the
// socket will not take now is queued and flushed when it becomes writable.
// The read side is a Threads::FdWatcher, so it runs under run(), runFor() and
// a plugin host's pumpEventLoop() alike.
class RemoteEngine final : public Engine
{
public:
    explicit RemoteEngine(int socket);
    ~RemoteEngine() override;

    RemoteEngine(const RemoteEngine&) = delete;
    RemoteEngine& operator=(const RemoteEngine&) = delete;

    void send(Command command) override;

    bool isConnected() const;

    // The helper closed its end, died, or sent a stream this side cannot
    // read. Fires once; nothing is sent or received after it.
    std::function<void()> onDisconnected = [] {};

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace eacp::Graphics::WebEngine
