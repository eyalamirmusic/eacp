#pragma once

#include "../Common.h"
#include "FramePacer.h"

#include <memory>

namespace eacp::Threads
{
// Seconds. `delta` is 0 on the first frame and clamped to 0.1 across stalls.
struct FrameTime
{
    double time = 0.0;
    double delta = 0.0;
};

// Calls back on the main thread once per display refresh; on macOS headless or
// with no display active, from a 60 Hz timer. Keep the callback light (advance
// state, invalidate): ticks coalesce behind a busy main thread.
class DisplayLink
{
public:
    explicit DisplayLink(const Callback& cb);

    using FrameCallback = std::function<void(FrameTime)>;
    explicit DisplayLink(const FrameCallback& cb);

    // Stamps each call with a FrameTime, for frames driven from another trigger.
    static Callback timedTick(const FrameCallback& cb);

    // Skips refreshes so the callback runs at most `fps` times a second, with
    // FrameTime.delta spanning the skipped ones. 0 fires on every refresh. Any
    // time; takes effect on the next tick.
    void setMaxFps(int fps);
    int maxFps() const;

private:
    using RateLimit = FramePacer;

    static Callback rateLimited(const std::shared_ptr<RateLimit>& limit,
                                const Callback& tick);

    std::shared_ptr<RateLimit> rateLimit;
    Callback callback;

    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::Threads
