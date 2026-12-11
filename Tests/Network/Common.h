#pragma once

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/StdPath.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/Network/Network.h>
#include <Miro/Reflect.h>
#include <NanoTest/NanoTest.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

// Only a guard against a wedged fetch, never a speed bound: a stalled CI
// runner has stretched a loopback fetch that takes milliseconds past 5 s.
constexpr auto fetchTimeout = eacp::Time::MS {30000};

// Every server here binds port 0 and reports back what it got. Fixed ports do
// not survive this suite: NanoTest's CTest discovery runs each case in its own
// process, so a per-process counter hands every concurrent case the same number,
// and SO_REUSEADDR lets them all bind it and steal each other's connections.
inline std::string baseUrl(int port)
{
    return eacp::Strings::format("http://127.0.0.1:{}", port);
}

// A directory name under the temp directory, unique to this run and not yet
// created, removed with everything in it when this goes out of scope, so a
// check that fails part-way still cleans up. It is the directory's path, so
// `directory / name` works on it directly.
class ScratchDirectory : public eacp::FilePath
{
public:
    explicit ScratchDirectory(std::string_view name)
        : ScratchDirectory(eacp::TemporaryFile {"-" + std::string {name}})
    {
    }

private:
    explicit ScratchDirectory(eacp::TemporaryFile directory)
        : FilePath(directory.path())
        , owner(std::move(directory))
    {
    }

    eacp::TemporaryFile owner;
};

inline ScratchDirectory scratchDirectory(std::string_view name)
{
    return ScratchDirectory {name};
}

using eacp::Files::exists;
using eacp::Files::readFile;

// The servers, and the threads their blocking clients run on, exist only where
// the suite can open sockets of its own.
#if EACP_HAS_SOCKETS
// A handler that blocks has to run off the event loop, which is the same
// loop the reply has to travel back through.
inline eacp::HTTP::ServerOptions threadPoolOptions()
{
    auto options = eacp::HTTP::ServerOptions();
    options.threading = eacp::HTTP::ServerThreadingMode::ThreadPool;
    options.threadPoolSize = 2;
    return options;
}

// Runs work(0) to work(count - 1) on threads of their own while the loop
// spins, until the last returns or the budget runs out. Every case of a group
// shares one process, so a stop the last worker posts after the budget ran
// out must not end the next case's loop: it is dropped once this one returns.
inline bool runWorkersOffTheLoop(int count,
                                 const std::function<void(int)>& work,
                                 eacp::Time::MS budget = fetchTimeout)
{
    auto loopHasReturned = std::make_shared<bool>(false);
    auto remaining = std::make_shared<std::atomic<int>>(count);
    auto workers = eacp::Vector<eacp::Threads::Thread>();
    workers.reserve(count);

    auto stopThisLoop = [loopHasReturned]
    {
        if (!*loopHasReturned)
            eacp::Threads::stopEventLoop();
    };

    auto startWorkers = [&]
    {
        for (auto i = 0; i < count; ++i)
        {
            workers.emplace_back(
                [&, i]
                {
                    work(i);

                    if (remaining->fetch_sub(1) == 1)
                        eacp::Threads::callAsync(stopThisLoop);
                });
        }
    };

    auto stopped = eacp::Threads::runEventLoopFor(budget, startWorkers);
    *loopHasReturned = true;

    for (auto& worker: workers)
        worker.join();

    return stopped;
}

inline bool runOffTheLoop(const std::function<void()>& work,
                          eacp::Time::MS budget = fetchTimeout)
{
    return runWorkersOffTheLoop(1, [&](int) { work(); }, budget);
}

inline eacp::HTTP::Response performOffTheLoop(eacp::HTTP::Server& server,
                                              const eacp::HTTP::Request& req)
{
    auto response = eacp::HTTP::Response();
    auto perform = [&] { response = req.perform(); };
    nano::check(runOffTheLoop(perform));
    server.stop();
    return response;
}

struct Exchange
{
    eacp::HTTP::Response clientResponse;
    bool completed = false;
};

inline void performExchange(eacp::HTTP::Server& server,
                            const eacp::HTTP::Request& clientRequest,
                            Exchange& out)
{
    out.completed = runOffTheLoop(
        [&] { out.clientResponse = eacp::HTTP::httpRequest(clientRequest); });
    server.stop();
}
#endif

struct GreetRequest
{
    std::string name;
    MIRO_REFLECT(name)
};

struct GreetResponse
{
    std::string greeting;
    MIRO_REFLECT(greeting)
};

// A bound for calls that must not wait for a server that is deliberately
// stalled - the client's own timeout, or the fact that a request is
// asynchronous, is what has to end them. The stalled handlers never answer
// while the assertions run, so any completion at all already proves that; the
// bound only has to sit clear of the stalls a shared runner inflicts on every
// process at once. Windows CI showed how far that reaches: in one burst a
// pure-logic test went from 0.01s to 0.36s and a 250ms-limited request from
// 0.30s to just over a second, which is where the previous 1000ms bound
// failed.
constexpr auto withoutWaitingForTheServer = eacp::Time::MS {3000};

// A server handler that has to still be in flight when the client gives up
// blocks here instead of sleeping for a fixed span. The test releases it once
// it has asserted, so teardown never waits out the tail of a sleep that has
// already served its purpose - which is where these suites used to spend most
// of their time. The bound on wait() is a backstop against a test that fails
// before releasing, not a timing the tests rely on.
#if EACP_HAS_SOCKETS
struct StallGate
{
    ~StallGate() { release(); }

    void wait()
    {
        auto lock = eacp::Threads::ScopedLock(mutex);
        opened.waitFor(lock, eacp::Time::MS {10000}, [this] { return isOpen; });
    }

    void release()
    {
        {
            auto lock = eacp::Threads::ScopedLock(mutex);
            isOpen = true;
        }

        opened.notifyAll();
    }

    eacp::Threads::Mutex mutex;
    eacp::Threads::ConditionVariable opened;
    bool isOpen = false;
};
#endif
