#pragma once

#include "GameInputQueue.h"

namespace eacp::Graphics
{

// Pushes from threads of its own, nothing while `active` is false or after
// destruction. Created and destroyed on the main thread.
struct GameInputBackend
{
    virtual ~GameInputBackend() = default;

    // Main thread. True makes GameInput ignore the window's own events.
    virtual bool ownsKeys() const = 0;
    virtual bool ownsMouse() const = 0;

    // Main thread, once `active` is true again.
    virtual void resumed() {}
};

// Null where the platform has no feed.
std::unique_ptr<GameInputBackend>
    makeGameInputBackend(GameInputQueue& queue, const std::atomic<bool>& active);

} // namespace eacp::Graphics
