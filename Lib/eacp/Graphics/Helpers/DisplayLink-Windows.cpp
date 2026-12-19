#include <eacp/Core/Utils/UniqueHandle-Windows.h>

#include "DisplayLink.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Threads/ThreadUtils.h>

#include <dcomp.h>

#include <atomic>

namespace eacp::Threads
{
namespace
{
struct TickState
{
    explicit TickState(const Callback& cbToUse)
        : cb(cbToUse)
    {
    }

    Callback cb;
    std::atomic<bool> alive {true};
    std::atomic<bool> pending {false};
};

using WaitForCompositorClockFn = DWORD(WINAPI*)(UINT, const HANDLE*, DWORD);

WaitForCompositorClockFn loadCompositorClock(HMODULE dcomp)
{
    if (dcomp == nullptr)
        return nullptr;

    return procAddress<WaitForCompositorClockFn>(
        dcomp, "DCompositionWaitForCompositorClock");
}
} // namespace

struct DisplayLink::Native
{
    explicit Native(const Callback& cb)
        : state(std::make_shared<TickState>(cb))
    {
        assertMainThread();

        stopEvent.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        dcomp = LoadLibraryW(L"dcomp.dll");
        waitForClock = loadCompositorClock(dcomp);
        thread.start([this] { waitLoop(); });
    }

    ~Native()
    {
        assertMainThread();

        state->alive = false;
        SetEvent(stopEvent.get());
        thread.join();
        stopEvent.reset();

        if (dcomp != nullptr)
            FreeLibrary(dcomp);
    }

    void waitLoop()
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

        while (waitForNextTick())
            postTick();
    }

    // False once the stop event is signalled.
    bool waitForNextTick() const
    {
        if (waitForClock != nullptr)
        {
            const auto stop = stopEvent.get();
            auto wait = waitForClock(1, &stop, INFINITE);

            if (wait == WAIT_OBJECT_0)
                return false;

            if (wait == WAIT_OBJECT_0 + 1)
                return true;
        }

        return WaitForSingleObject(stopEvent.get(), 16) == WAIT_TIMEOUT;
    }

    void postTick() const
    {
        if (state->pending.exchange(true))
            return;

        callAsync(
            [tickState = state]
            {
                tickState->pending = false;

                if (tickState->alive)
                    tickState->cb();
            });
    }

    std::shared_ptr<TickState> state;
    Windows::UniqueHandle stopEvent;
    HMODULE dcomp = nullptr;
    WaitForCompositorClockFn waitForClock = nullptr;
    Thread thread {{.name = "DisplayLink"}};
};

DisplayLink::DisplayLink(const FrameCallback& cb)
    : rateLimit(std::make_shared<RateLimit>())
    , callback(rateLimited(rateLimit, timedTick(cb)))
    , impl(callback)
{
}

} // namespace eacp::Threads
