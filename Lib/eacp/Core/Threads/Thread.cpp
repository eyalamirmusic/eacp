#include "Thread.h"
#include "EventLoop.h"
#include "Mutex.h"
#include "../App/Shutdown.h"
#include "../Platform/Platform.h"
#include "../Utils/Console.h"
#include "../Utils/Logging.h"
#include "../Utils/Singleton.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <future>
#include <iterator>
#include <memory>
#include <thread>
#include <vector>

namespace eacp::Threads
{
using AtomicId = std::atomic<std::thread::id>;

namespace
{
bool threadApplyOptions(const ThreadOptions& options)
{
    if (!options.name.empty())
        setCurrentThreadName(options.name);

    if (options.realtime)
        return setCurrentThreadRealtime(*options.realtime);

    setCurrentThreadPriority(options.priority);
    return false;
}

[[maybe_unused]] void threadReportNoThreads()
{
    static constinit auto reported = Logging::OnceFlag {};

    if (!reported.claim())
        return;

    Console::printError("Thread::start: this platform has no threads "
                        "(Platform::hasThreads()), so the body does not run");
}
} // namespace

struct StopState
{
    void request()
    {
        {
            auto lock = ScopedLock(mutex);
            requested = true;
        }

        requestMade.notifyAll();
    }

    bool waitFor(const Time::MS& timeout)
    {
        auto lock = ScopedLock(mutex);
        return requestMade.waitFor(lock, timeout, [this] { return isRequested(); });
    }

    bool isRequested() const { return requested.load(std::memory_order_acquire); }

    // Set under the mutex so a waiter cannot check it and then miss the notify.
    std::atomic<bool> requested {false};
    Mutex mutex;
    ConditionVariable requestMade;
};

StopToken::StopToken(std::shared_ptr<StopState> stateToUse)
    : state(std::move(stateToUse))
{
}

bool StopToken::isStopRequested() const
{
    return state->isRequested();
}

bool StopToken::waitForStopRequest(Time::MS timeout) const
{
    return state->waitFor(timeout);
}

struct Thread::Native
{
    void takeOver(Native& other)
    {
        thread.swap(other.thread);
        id.swap(other.id);
        other.exchangeStopState(exchangeStopState(other.currentStopState()));
        std::swap(options, other.options);
        realtime = other.realtime.exchange(realtime.load());
    }

    std::shared_ptr<StopState> currentStopState()
    {
        auto lock = ScopedLock(stopStateMutex);
        return stopState;
    }

    std::shared_ptr<StopState> exchangeStopState(std::shared_ptr<StopState> next)
    {
        auto lock = ScopedLock(stopStateMutex);
        stopState.swap(next);
        return next;
    }

    std::shared_ptr<StopState> replaceStopState()
    {
        auto next = std::make_shared<StopState>();
        exchangeStopState(next);
        return next;
    }

    std::thread thread;
    std::shared_ptr<AtomicId> id = std::make_shared<AtomicId>();
    ThreadOptions options;
    std::atomic<bool> realtime {false};

private:
    // Guards only the pointer, so requestStop() from another thread cannot
    // race start(), detach() or a move replacing it.
    Mutex stopStateMutex;
    std::shared_ptr<StopState> stopState = std::make_shared<StopState>();
};

Thread::Thread(const ThreadOptions& optionsToUse)
{
    setOptions(optionsToUse);
}

Thread::Thread(const Callback& body, const ThreadOptions& optionsToUse)
{
    setOptions(optionsToUse);
    start(body);
}

Thread::Thread(const StoppableCallback& body, const ThreadOptions& optionsToUse)
{
    setOptions(optionsToUse);
    start(body);
}

Thread::~Thread()
{
    stop();
}

Thread::Thread(Thread&& other) noexcept
{
    impl->takeOver(*other.impl);
}

Thread& Thread::operator=(Thread&& other) noexcept
{
    if (this != &other)
    {
        stop();
        impl->takeOver(*other.impl);
    }

    return *this;
}

void Thread::start(const Callback& body)
{
    start([body](StopToken) { body(); });
}

void Thread::start(const StoppableCallback& body)
{
    stop();

    auto token = StopToken {impl->replaceStopState()};

    if constexpr (!Platform::hasThreads())
    {
        threadReportNoThreads();
        return;
    }

    auto id = std::make_shared<AtomicId>();
    auto settled = std::make_shared<std::promise<bool>>();
    auto outcome = settled->get_future();

    auto run = [id, body, token, settled, options = impl->options]
    {
        id->store(std::this_thread::get_id());
        settled->set_value(threadApplyOptions(options));
        body(token);

        if (options.realtime)
            endCurrentThreadRealtime();
    };

    impl->id = id;
    impl->thread = std::thread {run};

    if (impl->options.realtime)
        impl->realtime = outcome.get();
}

void Thread::join()
{
    if (isJoinable())
    {
        assert(!isCurrentThread());
        impl->thread.join();
    }

    impl->realtime = false;
}

void Thread::requestStop()
{
    impl->currentStopState()->request();
}

void Thread::stop()
{
    if (isJoinable())
        requestStop();

    join();
}

void Thread::detach()
{
    if (isJoinable())
    {
        impl->thread.detach();
        impl->replaceStopState();
    }

    impl->realtime = false;
}

void Thread::setOptions(const ThreadOptions& optionsToUse)
{
    impl->options = optionsToUse;
}

const ThreadOptions& Thread::options() const
{
    return impl->options;
}

bool Thread::isRealtime() const
{
    return impl->realtime;
}

bool Thread::isJoinable() const
{
    return impl->thread.joinable();
}

bool Thread::isCurrentThread() const
{
    return impl->id->load() == std::this_thread::get_id();
}

namespace
{
struct LaunchedThread
{
    Thread thread;
    std::atomic<bool> finished {false};
};

using LaunchedThreads = std::vector<std::unique_ptr<LaunchedThread>>;

// Immortal: a static destructor would have to join, which can hang on a body
// that never returns, or deadlock under the loader lock when a DLL unloads.
struct LaunchRegistry
{
    Mutex mutex;
    LaunchedThreads threads;
};

std::atomic<bool> launchRegistryCreated {false};

LaunchRegistry& launchRegistry()
{
    auto& registry = Singleton::getImmortal<LaunchRegistry>();
    launchRegistryCreated = true;
    return registry;
}

void launchRunBody(const Callback& body)
{
    try
    {
        body();
    }
    catch (const std::exception& e)
    {
        LOG("Threads::launch: body threw: ", e.what());
    }
    catch (...)
    {
        LOG("Threads::launch: body threw an unknown exception");
    }
}

template <typename Predicate>
LaunchedThreads launchTakeIf(LaunchedThreads& threads, Predicate predicate)
{
    auto taken = LaunchedThreads {};
    auto split =
        std::stable_partition(threads.begin(),
                              threads.end(),
                              [&](auto& entry) { return !predicate(*entry); });

    std::move(split, threads.end(), std::back_inserter(taken));
    threads.erase(split, threads.end());
    return taken;
}

bool launchIsJoinableFromHere(const LaunchedThread& entry)
{
    return !entry.thread.isCurrentThread();
}

bool launchIsReapable(const LaunchedThread& entry)
{
    return entry.finished && launchIsJoinableFromHere(entry);
}

// A finished thread is taken whatever its option, so a pass that takes nothing
// leaves only the caller and threads still running that ask not to be waited
// for, and the loop in joinLaunchedThreads() ends.
bool launchIsJoinedAtShutdown(const LaunchedThread& entry)
{
    auto waitsForIt = entry.thread.options().joinAtShutdown || entry.finished;
    return waitsForIt && launchIsJoinableFromHere(entry);
}
std::atomic<bool> launchJoinRegistered {false};

void joinLaunchedThreadsAtShutdown()
{
    launchJoinRegistered = false;
    joinLaunchedThreads();
}

// Each pass of the shutdown callbacks clears the list, so the join is added
// again by the first launch after it.
void registerLaunchJoin()
{
    if (!launchJoinRegistered.exchange(true))
        Apps::addShutdownCallback(joinLaunchedThreadsAtShutdown,
                                  Apps::ShutdownOrder::last);
}
} // namespace

void launch(const Callback& body, const ThreadOptions& options)
{
    // With no threads the body runs on the main loop instead, as every
    // fire-and-forget job did before launch() existed (Platform::hasThreads).
    if constexpr (!Platform::hasThreads())
    {
        callAsync([body] { launchRunBody(body); });
        return;
    }

    auto& registry = launchRegistry();
    auto entry = std::make_unique<LaunchedThread>();
    auto* finished = &entry->finished;

    entry->thread.setOptions(options);
    entry->thread.start(
        [body, finished]
        {
            launchRunBody(body);
            finished->store(true);
        });

    // Joined as it goes out of scope, after the lock is released.
    auto reaped = LaunchedThreads {};

    {
        auto lock = ScopedLock(registry.mutex);
        reaped = launchTakeIf(registry.threads, launchIsReapable);
        registry.threads.push_back(std::move(entry));
    }

    registerLaunchJoin();
}

void joinLaunchedThreads()
{
    if (!launchRegistryCreated)
        return;

    auto& registry = launchRegistry();

    while (true)
    {
        auto taken = LaunchedThreads {};

        {
            auto lock = ScopedLock(registry.mutex);
            taken = launchTakeIf(registry.threads, launchIsJoinedAtShutdown);
        }

        if (taken.empty())
            return;
    }
}

int launchedThreadCount()
{
    if (!launchRegistryCreated)
        return 0;

    auto& registry = launchRegistry();
    auto lock = ScopedLock(registry.mutex);
    return static_cast<int>(registry.threads.size());
}
} // namespace eacp::Threads
