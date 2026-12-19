#include "Timer.h"
#include "EventLoop.h"

#include <emscripten/emscripten.h>

#include <memory>
#include <utility>

extern "C"
{
    int eacp_web_start_interval(void* state, double intervalMs);
    void eacp_web_stop_interval(int id);
    EMSCRIPTEN_KEEPALIVE void eacp_web_timer_tick(void* state);
}

namespace eacp::Threads
{
namespace
{
struct WebTimerState
{
    Callback cb = [] {};
    bool alive = true;
    bool tickQueued = false;
};

using WebTimerHandle = std::shared_ptr<WebTimerState>;

void queueTick(const WebTimerHandle& state)
{
    if (std::exchange(state->tickQueued, true))
        return;

    callAsync(
        [held = state]
        {
            held->tickQueued = false;

            if (held->alive)
                held->cb();
        });
}
} // namespace

struct Timer::Native
{
    Native(const Callback& cbToUse, double intervalSec)
        : state(std::make_shared<WebTimerState>(cbToUse))
    {
        assert(intervalSec > 0 && "Timer interval must be positive");
        intervalId = eacp_web_start_interval(&state, intervalSec * 1000.0);
    }

    ~Native()
    {
        state->alive = false;
        eacp_web_stop_interval(intervalId);
    }

    Native(const Native&) = delete;
    Native& operator=(const Native&) = delete;

    WebTimerHandle state;
    int intervalId = 0;
};

Timer::Timer(const Callback& cbToUse, Time::MS interval)
    : callback(cbToUse)
    , impl(cbToUse, (double) interval.count / 1000.0)
{
}

Timer::Timer(const Callback& cbToUse, int intervalHz)
    : callback(cbToUse)
    , impl(cbToUse, 1.0 / (double) intervalHz)
{
}
} // namespace eacp::Threads

void eacp_web_timer_tick(void* state)
{
    eacp::Threads::queueTick(*static_cast<eacp::Threads::WebTimerHandle*>(state));
}
