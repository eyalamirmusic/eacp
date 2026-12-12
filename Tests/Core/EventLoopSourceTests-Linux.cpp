#include "Common.h"
#include "SelfPipe.h"

#include <eacp/Core/Threads/EventLoop-Linux.h>

#include <poll.h>

using namespace nano;
using eacp::Threads::addLoopSource;
using eacp::Threads::isMainThread;
using eacp::Threads::removeLoopSource;
using eacp::Threads::runEventLoopUntil;

auto tWriteFromAnotherThreadWakesThePump =
    test("EventLoopSource/writeFromAnotherThreadWakesThePump") = []
{
    auto pipe = SelfPipe {};
    auto calls = 0;
    auto onLoopThread = false;

    addLoopSource(pipe.readFd(),
                  POLLIN,
                  [&]
                  {
                      ++calls;
                      onLoopThread = isMainThread();
                      pipe.drain();
                  });

    auto writer = eacp::Threads::Thread(
        [&]
        {
            eacp::Time::sleepMS(30);
            pipe.poke();
        });

    auto woke = runEventLoopUntil([&] { return calls > 0; }, eacp::Time::MS {2000});

    writer.join();
    removeLoopSource(pipe.readFd());

    check(woke);
    check(calls == 1);
    check(onLoopThread);
};

auto tRemovedSourceStopsFiring =
    test("EventLoopSource/removedSourceStopsFiring") = []
{
    auto pipe = SelfPipe {};
    auto calls = 0;

    addLoopSource(pipe.readFd(),
                  POLLIN,
                  [&]
                  {
                      ++calls;
                      pipe.drain();
                  });

    pipe.poke();
    runEventLoopUntil([&] { return calls > 0; }, eacp::Time::MS {2000});
    check(calls == 1);

    removeLoopSource(pipe.readFd());

    pipe.poke();
    runEventLoopUntil([&] { return calls > 1; }, eacp::Time::MS {100});

    check(calls == 1);

    pipe.drain();
};

auto tSourceCallbackCanPumpTheLoop =
    test("EventLoopSource/callbackCanPumpTheLoop") = []
{
    auto pipe = SelfPipe {};
    auto nestedRan = false;
    auto calls = 0;

    addLoopSource(pipe.readFd(),
                  POLLIN,
                  [&]
                  {
                      ++calls;
                      pipe.drain();

                      eacp::Threads::callAsync([&] { nestedRan = true; });
                      runEventLoopUntil([&] { return nestedRan; },
                                        eacp::Time::MS {2000});
                  });

    pipe.poke();
    runEventLoopUntil([&] { return calls > 0; }, eacp::Time::MS {2000});

    removeLoopSource(pipe.readFd());

    check(calls == 1);
    check(nestedRan);
};

// Nothing else here writes to the pipe, so the pump waking at all proves the
// prepare ran on the near side of poll().
auto tPrepareRunsBeforeThePollThatWakes =
    test("EventLoopSource/prepareRunsBeforeThePollThatWakes") = []
{
    auto pipe = SelfPipe {};
    auto prepares = 0;
    auto calls = 0;

    addLoopSource(
        pipe.readFd(),
        POLLIN,
        [&]
        {
            ++calls;
            pipe.drain();
        },
        [&]
        {
            // Once only: poking every turn would prove nothing about ordering.
            if (prepares++ == 0)
                pipe.poke();
        });

    auto woke = runEventLoopUntil([&] { return calls > 0; }, eacp::Time::MS {2000});

    removeLoopSource(pipe.readFd());

    check(woke);
    check(calls == 1);
    check(prepares > 0);
};

auto tReAddingReplacesTheCallback =
    test("EventLoopSource/reAddingReplacesTheCallback") = []
{
    auto pipe = SelfPipe {};
    auto first = 0;
    auto second = 0;

    addLoopSource(pipe.readFd(), POLLIN, [&] { ++first; });
    addLoopSource(pipe.readFd(),
                  POLLIN,
                  [&]
                  {
                      ++second;
                      pipe.drain();
                  });

    pipe.poke();
    runEventLoopUntil([&] { return second > 0; }, eacp::Time::MS {2000});

    removeLoopSource(pipe.readFd());

    check(first == 0);
    check(second == 1);
};
