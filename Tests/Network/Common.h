#pragma once

#include "../Gate.h"

#include <eacp/Core/Threads/EventLoop.h>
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
#include <cstdint>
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
    return "http://127.0.0.1:" + std::to_string(port);
}

inline std::string webSocketUrl(int port, std::string_view path = {})
{
    return "ws://127.0.0.1:" + std::to_string(port) + std::string {path};
}

// Bytes that differ from their neighbours and repeat only every 251, so a
// slice taken from the wrong offset never compares equal. The web suite's node
// server (Web/TestServer.mjs) sends the same ones.
inline std::string pattern(int offset, int size)
{
    auto bytes = std::string((std::size_t) size, '\0');

    for (auto i = 0; i < size; ++i)
        bytes[(std::size_t) i] = (char) ((offset + i) % 251);

    return bytes;
}

// Spins the loop for the whole span, where runEventLoopFor would return at the
// first stop: a case of a group can still have one in flight from the last.
inline void pumpIgnoringStops(eacp::Time::MS duration)
{
    eacp::Threads::runEventLoopUntil([] { return false; }, duration);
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
inline std::string baseUrl(const eacp::HTTP::Server& server)
{
    return baseUrl(server.boundPort());
}

inline std::string urlOf(const eacp::HTTP::Server& server, std::string_view path)
{
    return baseUrl(server) + std::string {path};
}

// The 206 a server honouring "Range: bytes=first-last" sends for entity.
inline eacp::HTTP::Response
    partialContent(const std::string& entity, std::int64_t first, std::int64_t last)
{
    auto res = eacp::HTTP::Response();
    res.statusCode = 206;
    res.content =
        entity.substr((std::size_t) first, (std::size_t) (last - first + 1));
    res.headers["Content-Range"] = "bytes " + std::to_string(first) + "-"
                                   + std::to_string(last) + "/"
                                   + std::to_string(entity.size());
    return res;
}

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
// blocks on a Gate (Tests/Gate.h) instead of sleeping for a fixed span. The
// test opens it once it has asserted, so teardown never waits out the tail of
// a sleep that has already served its purpose.
