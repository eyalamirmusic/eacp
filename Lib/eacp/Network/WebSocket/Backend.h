#pragma once

#include "WebSocket.h"

#include <memory>

namespace eacp::WebSocket
{

// Called from any thread, inside makeBackend too. closed or failed comes
// exactly once, and nothing after it.
class Sink
{
public:
    virtual ~Sink() = default;

    virtual void opened(const std::string& protocol) = 0;
    virtual void received(Message message) = 0;
    virtual void closed(int code, const std::string& reason) = 0;
    virtual void failed(const std::string& error) = 0;
};

// Connects from construction. send and close on the message thread, close at
// most once; the destructor does not wait on the network.
class Backend
{
public:
    virtual ~Backend() = default;

    virtual void send(const Message& message) = 0;
    virtual void close(int code, const std::string& reason) = 0;
};

std::unique_ptr<Backend> makeBackend(const std::string& url,
                                     const Options& options,
                                     std::shared_ptr<Sink> sink);

bool backendIsSupported();

} // namespace eacp::WebSocket
