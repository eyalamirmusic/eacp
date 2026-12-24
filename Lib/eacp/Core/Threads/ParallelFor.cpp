#include "ParallelFor.h"
#include "Mutex.h"
#include "ThreadPool.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>

namespace eacp::Threads
{
namespace
{
struct ParallelForRun
{
    void participate(int participant)
    {
        try
        {
            for (auto index = next++; index < count; index = next++)
                body(static_cast<int>(index), participant);
        }
        catch (...)
        {
            next = count;
            keepFirstError(std::current_exception());
        }
    }

    void keepFirstError(const std::exception_ptr& error)
    {
        auto lock = ScopedLock(mutex);

        if (firstError == nullptr)
            firstError = error;
    }

    const ParallelBody& body;
    const std::int64_t count;
    std::atomic<std::int64_t> next {0};
    Mutex mutex {};
    std::exception_ptr firstError {};
};

void runInParallel(ParallelForRun& run, int participants)
{
    // Its destructor drops the helpers still queued and waits for the others.
    auto helpers = TaskGroup {};

    for (auto participant = 1; participant < participants; ++participant)
    {
        auto help = [&run, participant] { run.participate(participant); };

        if (!helpers.submit(help))
            break;
    }

    run.participate(0);
}
} // namespace

int parallelParticipantCount(int count, int maxParticipants)
{
    auto available = std::max(ThreadPool::defaultThreadCount(), 1);

    if (maxParticipants > 0)
        available = std::min(available, maxParticipants);

    return std::clamp(count, 0, available);
}

void parallelFor(int count, const ParallelBody& body, int maxParticipants)
{
    auto participants = parallelParticipantCount(count, maxParticipants);

    if (participants <= 1)
    {
        for (auto index = 0; index < count; ++index)
            body(index, 0);

        return;
    }

    auto run = ParallelForRun {.body = body, .count = count};
    runInParallel(run, participants);

    if (run.firstError != nullptr)
        std::rethrow_exception(run.firstError);
}
} // namespace eacp::Threads
