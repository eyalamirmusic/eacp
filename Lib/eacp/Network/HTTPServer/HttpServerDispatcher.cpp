#include "HttpServerDispatcher.h"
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

struct EventLoopDispatcher : Dispatcher
{
    void dispatch(DispatchTask task) override
    {
        auto shared = std::make_shared<DispatchTask>(std::move(task));
        Threads::callAsync([shared] { runTask(*shared); });
    }

    void shutdown() override {}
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
