#include "Common.h"

#include <optional>

using namespace nano;

// Where there is no web worker, a job reports a crash as any other would.
namespace WasmJobFallbackTests
{
using namespace eacp;
using namespace eacp::Processes;

constexpr auto bound = Time::MS {5000};

struct FallbackJob
{
    FallbackJob()
    {
        auto options = WasmJobOptions {};
        options.onFinished = [this](const WasmJobResult& result)
        { results.add(result); };

        job.emplace(WasmModule {Strings::asBytes("module")}, std::move(options));
    }

    Vector<WasmJobResult> results;
    std::optional<WasmJob> job;
};

auto tCrashes = test("WasmJob/crashesWhereJobsCannotRun") = []
{
    check(!canRunWasmJobs());

    auto fallback = FallbackJob {};
    check(fallback.job->isRunning());
    check(fallback.results.empty());

    check(Threads::runEventLoopUntil([&] { return !fallback.results.empty(); },
                                     bound));
    check(!fallback.job->isRunning());
    check(fallback.results[0].status == WasmJobStatus::crashed);
    check(!fallback.results[0].crashMessage.empty());
};

auto tTerminated = test("WasmJob/canBeTerminatedWhereJobsCannotRun") = []
{
    auto fallback = FallbackJob {};
    fallback.job->terminate();

    check(Threads::runEventLoopUntil([&] { return !fallback.results.empty(); },
                                     bound));
    check(fallback.results.size() == 1);
    check(fallback.results[0].status == WasmJobStatus::terminated);
};

auto tDestroyed = test("WasmJob/reportsNothingOnceDestroyedWhereJobsCannotRun") = []
{
    auto fallback = FallbackJob {};
    fallback.job.reset();
    pumpFor(Time::MS {20});
    check(fallback.results.empty());
};
} // namespace WasmJobFallbackTests
