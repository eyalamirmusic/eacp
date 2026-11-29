#pragma once

#include "Protocol.h"

#include <functional>

namespace eacp::Graphics::WebEngine
{
// A WebKit engine as the WebView front sees it: commands in, events out,
// whether the engine runs in this process (InProcessEngine) or in a helper
// process at the far end of a pipe (RemoteEngine).
//
// Main thread only. onEvent is set before the first send, and an engine
// never calls it from inside send: events arrive on a later loop turn, so the
// front may destroy the engine from inside onEvent.
class Engine
{
public:
    virtual ~Engine() = default;

    virtual void send(Command command) = 0;

    std::function<void(Event)> onEvent = [](Event) {};
};
} // namespace eacp::Graphics::WebEngine
