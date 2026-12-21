#include "DisplayLink.h"

#include <eacp/Core/Utils/Time.h>

#include <algorithm>

namespace eacp::Threads
{
DisplayLink::DisplayLink(const Callback& cb)
    : DisplayLink(FrameCallback([cb](FrameTime) { cb(); }))
{
}

void DisplayLink::setMaxFps(int fps)
{
    rateLimit->setMaxFps(fps);
}

int DisplayLink::maxFps() const
{
    return rateLimit->maxFps();
}

Callback DisplayLink::rateLimited(const std::shared_ptr<RateLimit>& limit,
                                  const Callback& tick)
{
    auto lastTick = std::make_shared<Time::Instant>(Time::Instant::now());

    return [limit, lastTick, tick]
    {
        const auto now = Time::Instant::now();
        const auto period = (now - *lastTick).seconds();
        *lastTick = now;

        if (limit->advance(period))
            tick();
    };
}

Callback DisplayLink::timedTick(const FrameCallback& cb)
{
    struct TimingState
    {
        Time::Instant start;
        Time::Instant last;
        bool started = false;
    };

    auto state = std::make_shared<TimingState>();

    return [cb, state]
    {
        auto now = Time::Instant::now();

        if (!state->started)
        {
            state->start = now;
            state->last = now;
            state->started = true;
        }

        constexpr auto maxDelta = 0.1;

        auto frame = FrameTime {};
        frame.time = (now - state->start).seconds();
        frame.delta = std::min((now - state->last).seconds(), maxDelta);
        state->last = now;

        cb(frame);
    };
}
} // namespace eacp::Threads
