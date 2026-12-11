#include "Common.h"

#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Time.h>

using namespace nano;
using eacp::Threads::AsyncPromise;
using eacp::Threads::callAsync;

namespace
{
double measureWaitForLagAfterResolveMs()
{
    auto promise = AsyncPromise<int>();
    auto async = promise.get();
    auto sinceResolve = eacp::Time::Stopwatch {};

    async.then([&sinceResolve](const int&) { sinceResolve.restart(); });

    auto resolveLater = [promise]
    {
        eacp::Time::sleepMS(3);
        callAsync([promise] { promise.resolve(7); });
    };

    auto worker = eacp::Threads::Thread(resolveLater);

    auto value = async.waitFor(eacp::Time::MS {1000});
    auto lag = sinceResolve.elapsedMilliseconds();
    worker.join();

    check(value == 7);
    return lag;
}
} // namespace

// Before the fix nearly every attempt came back a refresh late, a median of
// 4.47-4.51 ms; after it the median is 9-16 us. The bound is on the median, so
// the odd attempt a shared CI runner preempts past 2 ms does not fail it.
auto tWaitForReturnsOnResolve =
    test("EventLoop/waitFor/returnsOnResolveNotAFrameLater") = []
{
    if constexpr (!eacp::Platform::hasThreads())
        return;

    constexpr auto attempts = 11;
    constexpr auto maxMedianLagMs = 2.0;

    auto lags = eacp::Time::Samples {};

    for (auto attempt = 0; attempt < attempts; ++attempt)
        lags.add(measureWaitForLagAfterResolveMs());

    check(lags.median() < maxMedianLagMs, "waitFor lag: " + lags.describe());
};
