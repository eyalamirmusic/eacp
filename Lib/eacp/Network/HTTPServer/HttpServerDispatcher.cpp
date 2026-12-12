#include "HttpServerDispatcher.h"
#include "ResponseBuilders.h"
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Threads/ThreadPool.h>
#include <algorithm>

#include <deque>

namespace eacp::HTTP
{

namespace
{

void runTask(DispatchTask& task)
{
    auto response = task.handler ? task.handler(task.request) : Response();
    task.sendResponse(response);
}

// A request waits in the event loop's queue, possibly past the server's stop
// and the end of whatever the handler captured, so one that comes up after
// shutdown() is answered 503 without the handler.
struct EventLoopDispatcher : Dispatcher
{
    struct State
    {
        Threads::Mutex mutex;
        Threads::ConditionVariable idle;
        bool stopped = false;
        bool handlerRunning = false;
    };

    void dispatch(DispatchTask task) override
    {
        auto shared = std::make_shared<DispatchTask>(std::move(task));
        Threads::callAsync([shared, state = state]
                           { runUnlessStopped(*state, *shared); });
    }

    // Off the loop thread, waits out a handler already running on it.
    void shutdown() override
    {
        auto lock = Threads::ScopedLock(state->mutex);
        state->stopped = true;

        if (!Threads::isMainThread())
            state->idle.wait(lock, [this] { return !state->handlerRunning; });
    }

private:
    static void runUnlessStopped(State& state, DispatchTask& task)
    {
        if (!claimHandler(state))
        {
            task.sendResponse(makePlainTextResponse(503, "Server stopped"));
            return;
        }

        runTask(task);

        {
            auto lock = Threads::ScopedLock(state.mutex);
            state.handlerRunning = false;
        }

        state.idle.notifyAll();
    }

    static bool claimHandler(State& state)
    {
        auto lock = Threads::ScopedLock(state.mutex);

        if (state.stopped)
            return false;

        state.handlerRunning = true;
        return true;
    }

    std::shared_ptr<State> state = std::make_shared<State>();
};

struct ThreadPoolDispatcher : Dispatcher
{
    explicit ThreadPoolDispatcher(int poolSize)
    {
        auto count = std::max(1, poolSize);
        workers.reserve(count);
        for (auto i = 0; i < count; ++i)
            workers.emplace_back(
                [this] { workerLoop(); },
                Threads::ThreadOptions {.name = "HTTP Worker " + std::to_string(i)});
    }

    ~ThreadPoolDispatcher() override { shutdown(); }

    void dispatch(DispatchTask task) override
    {
        {
            auto lock = Threads::ScopedLock(mutex);
            if (stopping)
                return;
            queue.push_back(std::move(task));
        }
        cv.notifyOne();
    }

    void shutdown() override
    {
        {
            auto lock = Threads::ScopedLock(mutex);
            if (stopping)
                return;
            stopping = true;
        }
        cv.notifyAll();

        for (auto& t: workers)
            t.join();
        workers.clear();
    }

private:
    void workerLoop()
    {
        while (true)
        {
            auto task = DispatchTask();
            {
                auto lock = Threads::ScopedLock(mutex);
                cv.wait(lock, [this] { return stopping || !queue.empty(); });

                if (queue.empty())
                    return;

                task = std::move(queue.front());
                queue.pop_front();
            }
            runTask(task);
        }
    }

    Threads::Mutex mutex;
    Threads::ConditionVariable cv;
    std::deque<DispatchTask> queue;
    Vector<Threads::Thread> workers;
    bool stopping = false;
};

} // namespace

OwningPointer<Dispatcher> makeDispatcher(const ServerOptions& options)
{
    auto result = OwningPointer<Dispatcher>();

    if (options.threading == ServerThreadingMode::ThreadPool)
        result.create<ThreadPoolDispatcher>(options.threadPoolSize);
    else
        result.create<EventLoopDispatcher>();

    return result;
}

} // namespace eacp::HTTP
