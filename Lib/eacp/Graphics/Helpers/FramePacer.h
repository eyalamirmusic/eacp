#pragma once

#include <atomic>

namespace eacp::Threads
{
// Picks which ticks of a faster clock to act on, at most `fps` a second.
// setMaxFps from any thread; advance from the one thread that ticks.
class FramePacer
{
public:
    FramePacer() = default;

    FramePacer(const FramePacer&) = delete;
    FramePacer& operator=(const FramePacer&) = delete;

    // Zero, the default, fires on every tick.
    void setMaxFps(int fps);
    int maxFps() const;

    // `seconds` since the previous tick. The first tick always fires.
    bool advance(double seconds);

    // Makes the next tick fire.
    void reset();

private:
    std::atomic<int> fps {0};
    std::atomic<double> minInterval {0.0};

    double accumulated = 0.0;
    bool started = false;
};
} // namespace eacp::Threads
