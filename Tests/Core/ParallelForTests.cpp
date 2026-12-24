#include "Common.h"
#include <eacp/TestSupport/Gate.h>

#include <eacp/Core/Threads/ParallelFor.h>
#include <eacp/Core/Threads/ThreadPool.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <stdexcept>

using namespace nano;
using namespace eacp::Testing;

namespace ParallelForTests
{
using namespace eacp;
using namespace eacp::Threads;

Vector<int> zeros(int count)
{
    auto result = Vector<int> {};
    result.resize(count);
    std::fill(result.begin(), result.end(), 0);
    return result;
}

bool allEqual(const Vector<int>& values, int expected)
{
    auto matches = [expected](int value) { return value == expected; };
    return std::all_of(values.begin(), values.end(), matches);
}

struct BlockedSharedPool
{
    BlockedSharedPool()
    {
        auto threads = ThreadPool::shared().threadCount();

        for (auto i = 0; i < threads; ++i)
        {
            auto block = [this, threads]
            {
                if (++blocked == threads)
                    allBlocked.open();

                release.wait();
            };

            tasks.submit(block);
        }

        check(allBlocked.wait());
    }

    ~BlockedSharedPool() { release.open(); }

    std::atomic<int> blocked {0};
    Gate allBlocked;
    Gate release;
    TaskGroup tasks;
};

auto tEveryIndexOnce = test("ParallelFor/runsEveryIndexExactlyOnce") = []
{
    for (auto count: {2, 3, 17, 1000, 20000})
    {
        auto runs = zeros(count);
        auto body = [&runs](int index, int) { ++runs[index]; };
        parallelFor(count, body);
        check(allEqual(runs, 1));
    }
};

auto tNothingToDo = test("ParallelFor/zeroOrFewerIndicesRunNothing") = []
{
    auto runs = 0;
    auto body = [&runs](int, int) { ++runs; };
    parallelFor(0, body);
    parallelFor(-3, body);

    check(runs == 0);
    check(parallelParticipantCount(0) == 0);
    check(parallelParticipantCount(-3) == 0);
};

auto tOneRunsInline = test("ParallelFor/oneIndexRunsOnTheCaller") = []
{
    auto runs = 0;
    auto body = [&runs](int index, int participant)
    {
        ++runs;
        check(index == 0);
        check(participant == 0);
        check(isMainThread());
    };

    parallelFor(1, body);
    check(runs == 1);
    check(parallelParticipantCount(1) == 1);
};

auto tMaxOneRunsInline =
    test("ParallelFor/oneParticipantRunsInOrderOnTheCaller") = []
{
    auto order = Vector<int> {};
    auto body = [&order](int index, int participant)
    {
        order.add(index);
        check(participant == 0);
        check(isMainThread());
    };

    parallelFor(4, body, 1);
    check(order == Vector<int> {0, 1, 2, 3});
};

auto tParticipantCount = test("ParallelFor/participantCountIsBounded") = []
{
    auto all = parallelParticipantCount(1000000);
    check(all >= 1);
    check(all <= std::max(ThreadPool::defaultThreadCount(), 1));
    check(parallelParticipantCount(1000000, 1) == 1);
    check(parallelParticipantCount(1000000, 2) == std::min(all, 2));
    check(parallelParticipantCount(2) == std::min(all, 2));
};

auto tHelpersTakePart = test("ParallelFor/aHelperRunsBesideTheCaller") = []
{
    if (parallelParticipantCount(2) < 2)
        return;

    auto started = std::atomic<int> {0};
    auto bothRunning = Gate {};
    auto met = std::atomic<int> {0};

    auto body = [&](int, int)
    {
        if (++started == 2)
            bothRunning.open();

        if (bothRunning.wait())
            ++met;
    };

    parallelFor(2, body);
    check(met == 2);
};

auto tParticipantsAreExclusive =
    test("ParallelFor/runningParticipantsNeverShareAnIndex") = []
{
    constexpr auto count = 5000;

    for (auto maxParticipants: {0, 2, 3})
    {
        auto participants = parallelParticipantCount(count, maxParticipants);
        auto busy = std::make_unique<std::atomic<bool>[]>(participants);
        auto scratch = zeros(participants);
        auto outOfRange = std::atomic<int> {0};
        auto shared = std::atomic<int> {0};

        auto body = [&](int index, int participant)
        {
            if (participant < 0 || participant >= participants)
            {
                ++outOfRange;
                return;
            }

            if (busy[participant].exchange(true))
                ++shared;

            ++scratch[participant];

            if (index % 16 == 0)
                yieldCurrentThread();

            busy[participant] = false;
        };

        parallelFor(count, body, maxParticipants);

        check(outOfRange == 0);
        check(shared == 0);

        auto total = 0;

        for (auto ran: scratch)
            total += ran;

        check(total == count);
    }
};

auto tBlockedPool = test("ParallelFor/completesAloneWhileThePoolIsBlocked") = []
{
    auto runs = zeros(500);
    auto byHelpers = std::atomic<int> {0};

    auto body = [&](int index, int participant)
    {
        ++runs[index];

        if (participant != 0)
            ++byHelpers;
    };

    {
        auto blocked = BlockedSharedPool {};
        parallelFor(runs.size(), body);
        check(allEqual(runs, 1));
        check(byHelpers == 0);
    }

    check(ThreadPool::shared().waitUntilIdleFor(threadTestBound));
    check(allEqual(runs, 1));
};

auto tNoMainThreadCallbacks = test("ParallelFor/runsNoQueuedMainThreadCallback") = []
{
    auto called = std::make_shared<std::atomic<int>>(0);
    auto count = [called] { ++*called; };
    auto worked = Gate {};

    callAsync(count);
    ThreadPool::shared().submit(
        PoolTask {.work = [&worked] { worked.open(); }, .onMainThread = count});
    check(worked.wait());

    auto calledInside = std::atomic<int> {0};
    auto body = [&](int, int)
    {
        calledInside += called->load();
        Time::sleep(Time::MS {1});
    };

    parallelFor(64, body);

    check(calledInside == 0);
    check(*called == 0);
    check(runEventLoopUntil([&] { return *called == 2; }, threadTestBound));
};

auto tRethrows = test("ParallelFor/rethrowsOnTheCallerOnceAllHaveFinished") = []
{
    for (auto throwingIndex: {0, 1, 40, 199})
    {
        auto running = std::atomic<int> {0};
        auto caught = std::string {};

        auto body = [&](int index, int)
        {
            ++running;
            yieldCurrentThread();
            --running;

            if (index == throwingIndex)
                throw std::runtime_error {"from the body"};
        };

        try
        {
            parallelFor(200, body);
        }
        catch (const std::runtime_error& error)
        {
            caught = error.what();
        }

        check(caught == "from the body");
        check(running == 0);
    }
};

auto tHelperThrows = test("ParallelFor/rethrowsWhatAHelperThrew") = []
{
    if (parallelParticipantCount(2) < 2)
        return;

    auto helperStarted = Gate {};
    auto body = [&](int, int participant)
    {
        if (participant == 0)
        {
            helperStarted.wait();
            return;
        }

        helperStarted.open();
        throw std::runtime_error {"from a helper"};
    };

    auto caught = std::string {};

    try
    {
        parallelFor(2, body);
    }
    catch (const std::runtime_error& error)
    {
        caught = error.what();
    }

    check(caught == "from a helper");
};

auto tOnlyOneError = test("ParallelFor/everyBodyThrowingRethrowsOne") = []
{
    for (auto pass = 0; pass < 50; ++pass)
    {
        auto runs = std::atomic<int> {0};
        auto caught = 0;

        auto body = [&runs](int index, int)
        {
            ++runs;
            throw index;
        };

        try
        {
            parallelFor(1000, body);
        }
        catch (int)
        {
            ++caught;
        }

        check(caught == 1);
        check(runs <= parallelParticipantCount(1000));
    }
};

auto tNested = test("ParallelFor/nestsInsideItself") = []
{
    static constexpr auto side = 16;
    auto runs = zeros(side * side * side);

    auto outer = [&runs](int x, int)
    {
        auto middle = [&runs, x](int y, int)
        {
            auto inner = [&runs, x, y](int z, int)
            { ++runs[(x * side + y) * side + z]; };

            parallelFor(side, inner);
        };

        parallelFor(side, middle);
    };

    for (auto pass = 1; pass <= 10; ++pass)
    {
        parallelFor(side, outer);
        check(allEqual(runs, pass));
    }
};

auto tInsidePoolTasks = test("ParallelFor/runsInsideEveryPoolThreadAtOnce") = []
{
    auto& pool = ThreadPool::shared();
    auto tasks = pool.threadCount() * 4;
    static constexpr auto count = 300;
    auto runs = zeros(tasks * count);

    for (auto task = 0; task < tasks; ++task)
    {
        auto work = [&runs, task]
        {
            auto body = [&runs, task](int index, int)
            { ++runs[task * count + index]; };

            parallelFor(count, body);
        };

        check(pool.submit(work));
    }

    check(pool.waitUntilIdleFor(threadTestBound));
    check(allEqual(runs, 1));
};

auto tStress = test("ParallelFor/repeatedShortCallsRunEveryIndex") = []
{
    constexpr auto passes = 5000;
    auto wrong = 0;

    for (auto pass = 0; pass < passes; ++pass)
    {
        auto runs = zeros(2 + pass % 40);
        auto body = [&runs](int index, int) { ++runs[index]; };
        parallelFor(runs.size(), body);

        if (!allEqual(runs, 1))
            ++wrong;
    }

    check(wrong == 0);
};
} // namespace ParallelForTests
