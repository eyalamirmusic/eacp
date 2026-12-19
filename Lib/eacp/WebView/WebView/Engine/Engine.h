#pragma once

#include "Protocol.h"

#include <functional>

namespace eacp::Graphics::WebEngine
{
// Main thread only. Set onEvent before the first send; it runs on a later
// loop turn, never inside send, and may destroy the engine.
class Engine
{
public:
    virtual ~Engine() = default;

    virtual void send(Command command) = 0;

    std::function<void(Event)> onEvent = [](Event) {};
};
} // namespace eacp::Graphics::WebEngine
