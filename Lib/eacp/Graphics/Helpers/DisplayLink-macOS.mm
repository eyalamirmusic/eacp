#include "DisplayLink.h"
#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Threads/Timer.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>

#include <atomic>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace eacp::Threads
{

struct DisplayLink::Native
{
    // `alive` is touched on the main thread only.
    struct State
    {
        explicit State(const Callback& cb)
            : callback(cb)
        {
        }

        Callback callback;
        bool alive = true;

        std::atomic<bool> pending {false};
    };

    Native(const Callback& cb)
        : state(std::make_shared<State>(cb))
    {
        assertMainThread();

        if (hasNoDisplayToFollow())
        {
            startFallbackTimer();
            return;
        }

        CVDisplayLinkCreateWithActiveCGDisplays(&displayLink);

        auto pending = state;

        CVDisplayLinkSetOutputHandler(
            displayLink,
            ^CVReturn(CVDisplayLinkRef,
                      const CVTimeStamp*,
                      const CVTimeStamp*,
                      CVOptionFlags,
                      CVOptionFlags*) {
              postTick(pending);
              return kCVReturnSuccess;
            });

        CVDisplayLinkStart(displayLink);
    }

    static bool hasNoDisplayToFollow()
    {
        if (Apps::getAppEnvironment().headless)
            return true;

        auto activeDisplays = std::uint32_t {0};
        CGGetActiveDisplayList(0, nullptr, &activeDisplays);
        return activeDisplays == 0;
    }

    void startFallbackTimer()
    {
        constexpr auto nominalRefreshHz = 60;

        auto ticking = state;
        auto tick = [ticking]
        {
            if (ticking->alive)
                ticking->callback();
        };

        fallbackTimer = makeOwned<Timer>(tick, nominalRefreshHz);
    }

    static void postTick(std::shared_ptr<State> state)
    {
        if (state->pending.exchange(true))
            return;

        dispatch_async(dispatch_get_main_queue(), ^{
          state->pending = false;

          if (state->alive)
              state->callback();
        });
    }

    ~Native()
    {
        assertMainThread();
        state->alive = false;
        fallbackTimer = nullptr;

        if (displayLink == nullptr)
            return;

        CVDisplayLinkStop(displayLink);
        CVDisplayLinkRelease(displayLink);
    }

    std::shared_ptr<State> state;
    CVDisplayLinkRef displayLink {};
    OwningPointer<Timer> fallbackTimer;
};

DisplayLink::DisplayLink(const FrameCallback& cb)
    : rateLimit(std::make_shared<RateLimit>())
    , callback(rateLimited(rateLimit, timedTick(cb)))
    , impl(callback)
{
}

} // namespace eacp::Threads

#pragma clang diagnostic pop
