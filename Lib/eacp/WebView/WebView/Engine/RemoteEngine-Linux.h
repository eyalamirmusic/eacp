#pragma once

#include "Engine.h"

#include <memory>

namespace eacp::Graphics::WebEngine
{
// Takes ownership of `socket`, one end of a socketpair(AF_UNIX, SOCK_STREAM)
// whose other end the helper holds. Sends never block.
class RemoteEngine final : public Engine
{
public:
    explicit RemoteEngine(int socket);
    ~RemoteEngine() override;

    RemoteEngine(const RemoteEngine&) = delete;
    RemoteEngine& operator=(const RemoteEngine&) = delete;

    void send(Command command) override;

    bool isConnected() const;

    // Fires once; nothing is sent or received after it.
    std::function<void()> onDisconnected = [] {};

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace eacp::Graphics::WebEngine
