#include "Common.h"
#include "../Gate.h"
#include "ThreadNames.h"

#include <atomic>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

using namespace nano;

namespace ThreadTests
{
using eacp::LOG;
using eacp::Threads::RealtimeOptions;
using eacp::Threads::Thread;
using eacp::Threads::ThreadOptions;
using eacp::Threads::Detail::machTicksFromMilliseconds;
using eacp::Threads::Detail::realtimeConstraintFor;
using eacp::Threads::Detail::realtimeSchedulerPriority;

void pause()
{
    eacp::Time::sleep(eacp::Time::MS {20});
}

auto tDefaultIsEmpty = test("Thread/defaultHoldsNoThread") = []
{
    auto thread = Thread {};
    check(!thread.isJoinable());
    check(!thread.isCurrentThread());
    thread.join();
    check(!thread.isJoinable());
};

auto tRunsOnAnotherThread = test("Thread/bodyRunsOnAnotherThread") = []
{
    auto onMain = true;
    auto current = false;
    auto ran = false;
    auto thread = Thread {};

    auto body = [&]
    {
        onMain = eacp::Threads::isMainThread();
        current = thread.isCurrentThread();
        ran = true;
    };

    thread.start(body);
    check(thread.isJoinable());
    check(!thread.isCurrentThread());
    thread.join();

    check(ran);
    check(!onMain);
    check(current);
    check(!thread.isJoinable());
};

auto tConstructorStarts = test("Thread/constructorStartsTheBody") = []
{
    auto ran = std::atomic<bool> {false};
    auto body = [&] { ran = true; };

    auto thread = Thread {body};
    thread.join();

    check(ran);
};

auto tDestructionJoins = test("Thread/destructionJoins") = []
{
    auto finished = std::atomic<bool> {false};

    auto body = [&]
    {
        pause();
        finished = true;
    };

    {
        auto thread = Thread {body};
    }

    check(finished);
};

auto tJoinableAfterBody = test("Thread/staysJoinableAfterTheBodyReturns") = []
{
    auto finished = Gate {};
    auto thread = Thread {[&] { finished.open(); }};

    check(finished.wait());
    pause();
    check(thread.isJoinable());

    thread.join();
    check(!thread.isJoinable());

    thread.start([&] {});
    pause();
    check(thread.isJoinable());

    thread.detach();
    check(!thread.isJoinable());
};

auto tStartAgain = test("Thread/startAfterARunRunsAgain") = []
{
    auto runs = std::atomic<int> {0};
    auto body = [&] { ++runs; };

    auto thread = Thread {body};
    thread.join();
    thread.start(body);
    thread.start(body);
    thread.join();

    check(runs == 3);
};

auto tMoveConstruction = test("Thread/moveConstructionTakesTheThread") = []
{
    auto finished = std::atomic<bool> {false};

    auto body = [&]
    {
        pause();
        finished = true;
    };

    auto source = Thread {body};
    auto target = Thread {std::move(source)};

    check(!source.isJoinable());
    check(target.isJoinable());

    target.join();
    check(finished);
};

auto tMoveAssignment = test("Thread/moveAssignmentJoinsAndTakesTheThread") = []
{
    auto first = std::atomic<bool> {false};
    auto second = std::atomic<bool> {false};

    auto firstBody = [&]
    {
        pause();
        first = true;
    };

    auto secondBody = [&]
    {
        pause();
        second = true;
    };

    auto target = Thread {firstBody};
    auto source = Thread {secondBody};

    target = std::move(source);

    check(first);
    check(!source.isJoinable());
    check(target.isJoinable());

    target.join();
    check(second);
};

auto tJoinTwice = test("Thread/joinTwiceIsHarmless") = []
{
    auto ran = std::atomic<bool> {false};
    auto body = [&] { ran = true; };

    auto thread = Thread {body};
    thread.join();
    thread.join();

    check(ran);
    check(!thread.isJoinable());
};

auto tDetach = test("Thread/detachLetsTheBodyRunOn") = []
{
    auto release = Gate {};
    auto finished = std::make_shared<Gate>();
    auto ranOnIt = std::make_shared<std::atomic<bool>>(false);
    auto thread = Thread {};

    thread.start(
        [&release, finished, ranOnIt, &thread]
        {
            release.wait();
            *ranOnIt = thread.isCurrentThread();
            finished->open();
        });

    thread.detach();
    check(!thread.isJoinable());
    check(!thread.isRealtime());

    release.open();
    check(finished->wait());
    check(*ranOnIt);

    thread.detach();
    thread.join();
};

auto tHardwareConcurrency = test("Thread/hardwareConcurrencyCountsCores") = []
{ check(eacp::Threads::hardwareConcurrency() >= 1); };

auto tYield = test("Thread/yieldCurrentThreadReturns") = []
{
    auto stop = std::atomic<bool> {false};
    auto spins = std::atomic<int> {0};

    auto spinner = Thread {[&]
                           {
                               while (!stop)
                               {
                                   ++spins;
                                   eacp::Threads::yieldCurrentThread();
                               }
                           }};

    while (spins < 10)
        eacp::Threads::yieldCurrentThread();

    stop = true;
    spinner.join();
    check(spins >= 10);
};

struct ThreadTraits
{
    std::string name;
    int qos = -1;
};

ThreadTraits currentThreadTraits()
{
    return {currentThreadNameForTest(), currentQosForTest()};
}

auto tDefaultOptions = test("Thread/defaultOptionsAreEacpThreadAtNormal") = []
{
    auto thread = Thread {};
    check(thread.options().name == "EACP Thread");
    check(thread.options().priority == eacp::Threads::ThreadPriority::Normal);
    check(!thread.options().realtime.has_value());
    check(!thread.isRealtime());

    thread.start([] {});
    check(!thread.isRealtime());
};

auto tNamed = test("Thread/optionsNameTheThread") = []
{
    auto traits = ThreadTraits {};
    auto body = [&] { traits = currentThreadTraits(); };

    auto thread = Thread {body, {.name = "Thread Test"}};
    thread.join();
    check(traits.name == "Thread Test");
    check(thread.options().name == "Thread Test");

    thread.setOptions({.name = "Thread Again"});
    thread.start(body);
    thread.join();
    check(traits.name == "Thread Again");
};

auto tOptionsMove = test("Thread/moveCarriesTheOptions") = []
{
    auto source = Thread {ThreadOptions {.name = "Moved"}};
    auto target = Thread {std::move(source)};
    auto traits = ThreadTraits {};

    check(target.options().name == "Moved");
    target.start([&] { traits = currentThreadTraits(); });
    target.join();
    check(traits.name == "Moved");
};

auto tPriority = test("Thread/priorityIsAppliedOnTheThread") = []
{
    auto traits = ThreadTraits {};
    auto body = [&] { traits = currentThreadTraits(); };

    auto low = Thread {body, {.priority = eacp::Threads::ThreadPriority::Low}};
    low.join();

#if defined(__APPLE__)
    check(traits.qos == QOS_CLASS_UTILITY);
#endif

    auto high = Thread {body, {.priority = eacp::Threads::ThreadPriority::High}};
    high.join();

#if defined(__APPLE__)
    check(traits.qos == QOS_CLASS_USER_INITIATED);
#endif
};

auto tDefaultThread = test("Thread/defaultIsNamedAndNormalFromALowCreator") = []
{
    auto creatorTraits = ThreadTraits {};
    auto ours = ThreadTraits {};

    auto creatorBody = [&]
    {
        creatorTraits = currentThreadTraits();
        auto thread = Thread {[&] { ours = currentThreadTraits(); }};
        thread.join();
    };

    auto creator =
        Thread {creatorBody,
                {.name = "Creator", .priority = eacp::Threads::ThreadPriority::Low}};
    creator.join();

    check(creatorTraits.name == "Creator");
    check(ours.name == "EACP Thread");

#if defined(__APPLE__)
    check(creatorTraits.qos == QOS_CLASS_UTILITY);
    check(ours.qos == QOS_CLASS_DEFAULT);
#endif
};

auto tUnnamed = test("Thread/emptyNameLeavesTheThreadAsThePlatformNamesIt") = []
{
    auto plain = ThreadTraits {};
    auto ours = ThreadTraits {};

    auto creatorBody = [&]
    {
        auto plainThread = std::thread {[&] { plain = currentThreadTraits(); }};
        plainThread.join();

        auto thread = Thread {[&] { ours = currentThreadTraits(); },
                              ThreadOptions {.name = ""}};
        thread.join();
    };

    auto creator = Thread {creatorBody, {.name = "Creator"}};
    creator.join();

    check(ours.name == plain.name);
};

constexpr auto audioOptions = RealtimeOptions {
    .periodMs = 2.9, .processingTimeMs = 1.0, .maxProcessingTimeMs = 2.0};

auto tRealtime = test("Thread/realtimeIsSettledWhenStartReturns") = []
{
    auto seen = RealtimeProbe {};
    auto ran = false;
    auto release = Gate {};

    auto thread = Thread {[&]
                          {
                              seen = probeCurrentThreadRealtime();
                              ran = true;
                              release.wait();
                          },
                          ThreadOptions {.realtime = audioOptions}};

    auto granted = thread.isRealtime();
    release.open();
    thread.join();

    LOG("Thread realtime granted: ", granted);
    check(ran);

#if defined(__APPLE__)
    check(granted);
    check(seen.scheduledRealtime);
    check(seen.period == machTicksForTest(2.9));
    check(seen.computation == machTicksForTest(1.0));
    check(seen.constraint == machTicksForTest(2.0));
#elif defined(_WIN32)
    if (!granted)
        check(seen.priorityLevel == THREAD_PRIORITY_TIME_CRITICAL);
#elif defined(__ANDROID__)
    check(!granted);
#elif defined(__linux__)
    check(granted == seen.scheduledRealtime);

    if (granted)
        check(seen.schedulerPriority
              == realtimeSchedulerPriority(sched_get_priority_min(SCHED_RR),
                                           sched_get_priority_max(SCHED_RR)));
#endif
};

struct ChildSample
{
    RealtimeProbe realtime;
    int qos = -1;
};

ChildSample sampleCurrentThread()
{
    return {probeCurrentThreadRealtime(), currentQosForTest()};
}

auto tRealtimeChildren = test("Thread/threadsStartedByARealtimeThreadAreNot") = []
{
    auto parent = RealtimeProbe {};
    auto child = ChildSample {};
    auto poolChild = ChildSample {};
    auto granted = false;

    auto body = [&]
    {
        parent = probeCurrentThreadRealtime();

        auto thread = Thread {[&] { child = sampleCurrentThread(); }};
        thread.join();

        auto pool = eacp::Threads::ThreadPool {{.threadCount = 1}};
        pool.submit([&] { poolChild = sampleCurrentThread(); });
        check(pool.waitUntilIdleFor(threadTestBound));
    };

    auto realtime = Thread {body, ThreadOptions {.realtime = audioOptions}};
    granted = realtime.isRealtime();
    realtime.join();

    LOG("Realtime parent granted: ", granted);
    check(!child.realtime.scheduledRealtime);
    check(!poolChild.realtime.scheduledRealtime);

#if defined(__APPLE__)
    check(parent.scheduledRealtime);
    check(child.qos == QOS_CLASS_DEFAULT);
    check(poolChild.qos == QOS_CLASS_DEFAULT);
#elif defined(_WIN32)
    check(child.realtime.priorityLevel == THREAD_PRIORITY_NORMAL);
    check(poolChild.realtime.priorityLevel == THREAD_PRIORITY_NORMAL);
#elif defined(__linux__)
    check(granted == parent.scheduledRealtime);
#endif
};

auto tRealtimeResets =
    test("Thread/realtimeIsFalseAfterJoinAndWithoutTheOption") = []
{
    auto thread = Thread {[] {}, ThreadOptions {.realtime = audioOptions}};
    thread.join();
    check(!thread.isRealtime());

    thread.setOptions({});
    thread.start([] {});
    check(!thread.isRealtime());
    thread.join();
    check(!thread.isRealtime());
};

auto tRealtimeMath = test("Thread/realtimeConversionsFollowJuce") = []
{
    auto both = realtimeConstraintFor(audioOptions);
    check(both.periodMs == 2.9);
    check(both.computationMs == 1.0);
    check(both.constraintMs == 2.0);

    auto onlyMax = realtimeConstraintFor({.maxProcessingTimeMs = 3.0});
    check(onlyMax.periodMs == 0.0);
    check(onlyMax.computationMs == 3.0);
    check(onlyMax.constraintMs == 3.0);

    auto onlyPeriod = realtimeConstraintFor({.periodMs = 5.0});
    check(onlyPeriod.computationMs == 5.0);
    check(onlyPeriod.constraintMs == 5.0);

    auto nothing = realtimeConstraintFor({});
    check(nothing.periodMs == 0.0);
    check(nothing.computationMs == 10.0);
    check(nothing.constraintMs == 10.0);

    check(machTicksFromMilliseconds(1.0, 1, 1) == 1'000'000u);
    check(machTicksFromMilliseconds(1.0, 125, 3) == 24'000u);
    check(machTicksFromMilliseconds(0.0, 125, 3) == 0u);

    check(realtimeSchedulerPriority(1, 99) == 50);
    check(realtimeSchedulerPriority(0, 0) == 0);
    check(realtimeSchedulerPriority(-5, 10) == 5);

    auto audio = RealtimeOptions::forAudio(64, 48000.0);
    check(eacp::Maths::nearlyEqual(audio.maxProcessingTimeMs, 64.0 / 48.0, 1e-9));
    check(audio.periodMs == 0.0);
    check(audio.processingTimeMs == 0.0);
    check(RealtimeOptions::forAudio(0, 48000.0).maxProcessingTimeMs == 0.0);
};

using eacp::Threads::joinLaunchedThreads;
using eacp::Threads::launch;
using eacp::Threads::launchedThreadCount;

// Launches no-op bodies until one launch leaves only itself registered, which
// means it reaped every thread launched before it.
bool laterLaunchesReapEverything()
{
    for (auto attempt = 0; attempt < 500; ++attempt)
    {
        launch([] {});

        if (launchedThreadCount() == 1)
            return true;

        pause();
    }

    return false;
}

auto tLaunchNamed = test("Thread/launchRunsTheBodyWithItsName") = []
{
    joinLaunchedThreads();

    auto name = std::string {};
    launch([&] { name = currentThreadNameForTest(); }, {.name = "Launch Test"});
    joinLaunchedThreads();

    check(name == "Launch Test");
    check(launchedThreadCount() == 0);
};

auto tLaunchMany = test("Thread/manyLaunchesAllRunAndAreReaped") = []
{
    joinLaunchedThreads();

    auto runs = std::atomic<int> {0};

    for (auto i = 0; i < 64; ++i)
        launch([&] { ++runs; });

    check(laterLaunchesReapEverything());
    joinLaunchedThreads();

    check(runs == 64);
    check(launchedThreadCount() == 0);
};

auto tLaunchThrows = test("Thread/aLaunchedBodyThatThrowsIsReaped") = []
{
    joinLaunchedThreads();

    launch([] { throw std::runtime_error {"launched body"}; });
    launch([] { throw 42; });

    check(laterLaunchesReapEverything());
    joinLaunchedThreads();
    check(launchedThreadCount() == 0);
};

auto tLaunchJoined = test("Thread/joinLaunchedThreadsWaitsForARunningBody") = []
{
    joinLaunchedThreads();

    auto started = Gate {};
    auto finished = std::atomic<bool> {false};

    launch(
        [&]
        {
            started.open();
            pause();
            pause();
            finished = true;
        });

    check(started.wait());
    check(launchedThreadCount() == 1);

    joinLaunchedThreads();
    check(finished);
    check(launchedThreadCount() == 0);
};

auto tLaunchNested = test("Thread/launchFromALaunchedBody") = []
{
    joinLaunchedThreads();

    auto innerName = std::string {};

    auto inner = [&] { innerName = currentThreadNameForTest(); };
    auto outer = [&] { launch(inner, {.name = "Launch Inner"}); };

    launch(outer, {.name = "Launch Outer"});
    joinLaunchedThreads();

    check(innerName == "Launch Inner");
    check(launchedThreadCount() == 0);
};

auto tLaunchJoinFromInside =
    test("Thread/joinLaunchedThreadsFromALaunchedBodySkipsItself") = []
{
    joinLaunchedThreads();

    auto returned = std::atomic<bool> {false};

    launch(
        [&]
        {
            joinLaunchedThreads();
            returned = true;
        });

    joinLaunchedThreads();
    check(returned);
    check(launchedThreadCount() == 0);
};

// Joins until nothing is registered, for bodies released but perhaps not yet
// marked finished.
bool drainLaunchedThreads()
{
    for (auto attempt = 0; attempt < 500; ++attempt)
    {
        joinLaunchedThreads();

        if (launchedThreadCount() == 0)
            return true;

        pause();
    }

    return false;
}

void launchBlockedUntil(const std::shared_ptr<Gate>& release,
                        const std::shared_ptr<Gate>& started)
{
    launch(
        [release, started]
        {
            started->open();
            release->wait();
        },
        {.name = "Launch Unjoined", .joinAtShutdown = false});
}

auto tLaunchUnjoinedSkipped =
    test("Thread/joinLaunchedThreadsPassesARunningUnjoinedBody") = []
{
    joinLaunchedThreads();

    auto release = std::make_shared<Gate>();
    auto started = std::make_shared<Gate>();
    launchBlockedUntil(release, started);

    check(started->wait());
    joinLaunchedThreads();
    check(launchedThreadCount() == 1);

    release->open();
    check(drainLaunchedThreads());
};

auto tLaunchUnjoinedReaped = test("Thread/anUnjoinedBodyIsReapedOnceItFinishes") = []
{
    joinLaunchedThreads();

    auto release = std::make_shared<Gate>();
    auto started = std::make_shared<Gate>();
    launchBlockedUntil(release, started);

    check(started->wait());
    launch([] {});
    check(launchedThreadCount() >= 1);

    release->open();
    check(laterLaunchesReapEverything());
    joinLaunchedThreads();
    check(launchedThreadCount() == 0);
};

auto tLaunchDefaultStillJoined =
    test("Thread/joinLaunchedThreadsStillJoinsDefaultsBesideAnUnjoinedOne") = []
{
    joinLaunchedThreads();
    check(ThreadOptions {}.joinAtShutdown);

    auto release = std::make_shared<Gate>();
    auto started = std::make_shared<Gate>();
    launchBlockedUntil(release, started);
    check(started->wait());

    auto finished = std::make_shared<std::atomic<bool>>(false);

    launch(
        [finished]
        {
            pause();
            pause();
            *finished = true;
        });

    joinLaunchedThreads();
    check(*finished);
    check(launchedThreadCount() == 1);

    release->open();
    check(drainLaunchedThreads());
};

constexpr auto shortStopWait = eacp::Time::MS {20};

using eacp::Threads::StopToken;

auto tStopEndsALoopingBody = test("Thread/stop/endsABodyThatLoopsUntilAsked") = []
{
    auto started = Gate {};
    auto sawRequest = std::atomic<bool> {false};

    auto thread = Thread {[&](StopToken token)
                          {
                              started.open();

                              while (!token.isStopRequested())
                                  eacp::Threads::yieldCurrentThread();

                              sawRequest = true;
                          }};

    check(started.wait());
    thread.stop();

    check(sawRequest);
    check(!thread.isJoinable());
};

auto tStopWakesAWait = test("Thread/stop/requestWakesAWaitingBody") = []
{
    auto waiting = Gate {};
    auto woken = std::atomic<bool> {false};

    auto thread = Thread {[&](StopToken token)
                          {
                              waiting.open();
                              woken = token.waitForStopRequest(threadTestBound);
                          }};

    check(waiting.wait());
    pause();
    thread.requestStop();
    thread.join();

    check(woken);
};

auto tStopWaitTimesOut = test("Thread/stop/waitWithoutARequestTimesOut") = []
{
    auto requested = std::atomic<bool> {true};
    auto seen = std::atomic<bool> {true};

    auto thread = Thread {[&](StopToken token)
                          {
                              requested = token.waitForStopRequest(shortStopWait);
                              seen = token.isStopRequested();
                          }};
    thread.join();

    check(!requested);
    check(!seen);
};

auto tStopClearedByStart = test("Thread/stop/startGivesANewTokenWithNoRequest") = []
{
    auto first = std::optional<StopToken> {};
    auto thread = Thread {[&](StopToken token) { first = token; }};
    thread.stop();
    check(first.has_value());
    check(first->isStopRequested());

    thread.requestStop();

    auto sawRequest = std::atomic<bool> {true};
    thread.start([&](StopToken token) { sawRequest = token.isStopRequested(); });
    thread.join();

    check(!sawRequest);
};

auto tStopReachesAMovedBody =
    test("Thread/stop/bodyStartedBeforeAMoveSeesTheRequest") = []
{
    auto started = Gate {};
    auto sawRequest = std::atomic<bool> {false};

    auto source = Thread {[&](StopToken token)
                          {
                              started.open();
                              sawRequest = token.waitForStopRequest(threadTestBound);
                          }};

    check(started.wait());

    auto moved = Thread {std::move(source)};
    auto assigned = Thread {};
    assigned = std::move(moved);

    check(!source.isJoinable());
    check(!moved.isJoinable());

    assigned.stop();
    check(sawRequest);
};

auto tStopOnAssignment = test("Thread/stop/assigningOverARunningBodyStopsIt") = []
{
    auto started = Gate {};
    auto sawRequest = std::atomic<bool> {false};

    auto thread = Thread {[&](StopToken token)
                          {
                              started.open();
                              sawRequest = token.waitForStopRequest(threadTestBound);
                          }};

    check(started.wait());
    thread = Thread {};

    check(sawRequest);
    check(!thread.isJoinable());
};

auto tStopOnDestruction = test("Thread/stop/destructionEndsALoopingBody") = []
{
    auto started = Gate {};
    auto sawRequest = std::atomic<bool> {false};

    {
        auto thread = Thread {[&](StopToken token)
                              {
                                  started.open();

                                  while (!token.isStopRequested())
                                      token.waitForStopRequest(threadTestBound);

                                  sawRequest = true;
                              }};

        check(started.wait());
    }

    check(sawRequest);
};

auto tStopLeavesTokenlessBodies =
    test("Thread/stop/bodyWithoutATokenRunsToItsEnd") = []
{
    auto finished = std::atomic<bool> {false};

    {
        auto thread = Thread {[&]
                              {
                                  pause();
                                  finished = true;
                              }};
    }

    check(finished);
};

auto tStopSkipsDetached = test("Thread/stop/detachedBodyIsNotAsked") = []
{
    auto release = std::make_shared<Gate>();
    auto done = std::make_shared<Gate>();
    auto sawRequest = std::make_shared<std::atomic<bool>>(true);

    {
        auto thread = Thread {[release, done, sawRequest](StopToken token)
                              {
                                  release->wait();
                                  *sawRequest = token.isStopRequested();
                                  done->open();
                              }};
        thread.detach();
        thread.stop();
    }

    release->open();
    check(done->wait());
    check(!*sawRequest);
};

auto tRequestSkipsDetached =
    test("Thread/stop/requestAfterDetachDoesNotReachTheBody") = []
{
    auto release = std::make_shared<Gate>();
    auto done = std::make_shared<Gate>();
    auto sawRequest = std::make_shared<std::atomic<bool>>(true);

    auto thread = Thread {[release, done, sawRequest](StopToken token)
                          {
                              release->wait();
                              *sawRequest = token.isStopRequested();
                              done->open();
                          }};
    thread.detach();
    thread.requestStop();

    release->open();
    check(done->wait());
    check(!*sawRequest);
};

auto tRequestRacesRestart =
    test("Thread/stop/requestFromAnotherThreadDuringRestarts") = []
{
    auto target = Thread {};
    auto running = std::atomic<bool> {true};
    auto requests = std::atomic<int> {0};
    auto requesting = Gate {};

    auto requester = Thread {[&]
                             {
                                 while (running)
                                 {
                                     target.requestStop();
                                     ++requests;
                                     requesting.open();
                                 }
                             }};

    check(requesting.wait());

    for (auto i = 0; i < 200; ++i)
    {
        target.start([](StopToken token)
                     { token.waitForStopRequest(shortStopWait); });
        target = Thread {};
    }

    running = false;
    requester.join();
    check(requests > 0);
};
} // namespace ThreadTests
