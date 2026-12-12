#pragma once

#include "ThreadUtils.h"
#include "../Utils/Common.h"

namespace eacp::Threads
{
// Applied on the new thread before its body runs; an empty name leaves it
// unnamed. `realtime` replaces `priority`, falling back to High if refused.
struct ThreadOptions
{
    std::string name = "EACP Thread";
    ThreadPriority priority = ThreadPriority::Normal;
    std::optional<RealtimeOptions> realtime = std::nullopt;

    // Read by launch() alone: false lets joinLaunchedThreads() pass the thread
    // by while it runs, so shutdown abandons it as it would a detached one.
    bool joinAtShutdown = true;
};

struct StopState;

// Handed by value to a Thread body that takes one; stays valid when the Thread
// that started the body is moved, and after it is destroyed.
class StopToken
{
public:
    [[nodiscard]] bool isStopRequested() const;

    // Blocks until a stop is requested or the timeout passes; true when a stop
    // was requested.
    bool waitForStopRequest(Time::MS timeout) const;

private:
    friend class Thread;
    explicit StopToken(std::shared_ptr<StopState> stateToUse);

    std::shared_ptr<StopState> state;
};

using StoppableCallback = std::function<void(StopToken)>;

class Thread
{
public:
    Thread(const ThreadOptions& optionsToUse = {});
    Thread(const Callback& body, const ThreadOptions& optionsToUse = {});
    Thread(const StoppableCallback& body, const ThreadOptions& optionsToUse = {});

    // Calls stop(), so a body looping on its StopToken ends instead of hanging.
    ~Thread();

    // The running body's token moves with it. Assigning over a running body
    // stops it first, as the destructor does.
    Thread(Thread&& other) noexcept;
    Thread& operator=(Thread&& other) noexcept;

    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;

    // Stops a running body first; the new body gets a token with no request.
    void start(const Callback& body);
    void start(const StoppableCallback& body);
    void join();

    // The body sees the request only through its StopToken. stop() requests,
    // then joins; a detached body is not asked. requestStop() may be called
    // from any thread.
    void requestStop();
    void stop();

    // Lets the running thread go on alone; this object then holds no thread,
    // and a later requestStop() does not reach the detached body.
    void detach();

    // Takes effect at the next start().
    void setOptions(const ThreadOptions& optionsToUse);
    const ThreadOptions& options() const;

    // Whether the running thread was granted realtime; settled when start()
    // returns, false again after join().
    [[nodiscard]] bool isRealtime() const;

    [[nodiscard]] bool isJoinable() const;
    [[nodiscard]] bool isCurrentThread() const;

private:
    struct Native;
    Pimpl<Native> impl;
};

// Runs body on a Thread nobody owns, logging a throw. Joined once its body
// has returned, by a later launch() or joinLaunchedThreads(); at shutdown
// (restart() included, after the normal shutdown callbacks) too unless
// options.joinAtShutdown is false. Never by a static destructor.
void launch(const Callback& body, const ThreadOptions& options = {});

// Waits for every launched thread, and for those they launch, except the
// calling one and those still running with joinAtShutdown false. A no-op if
// nothing was launched. The first launch() after each shutdown pass adds this
// as a ShutdownOrder::last callback (Apps/Shutdown.h).
void joinLaunchedThreads();

// Launched threads not yet joined, running or finished, joinAtShutdown false
// included: after joinLaunchedThreads(), the ones it passed by.
int launchedThreadCount();
} // namespace eacp::Threads
