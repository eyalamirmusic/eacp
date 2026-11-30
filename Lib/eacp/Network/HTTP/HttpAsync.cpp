#include "HttpAsync.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Utils/Singleton.h>

#include <atomic>
#include <thread>

namespace eacp::HTTP
{

DownloadRequest::DownloadRequest(const std::string& urlToUse,
                                 const std::string& filePathToUse)
    : Request(urlToUse)
    , filePath(filePathToUse)
{
}

namespace
{
using PerformFn = std::function<Response(const Request&)>;

// One request in flight: the callback waiting on the message thread, the
// progress block the worker writes into - which is how a cancel reaches a
// transfer already under way - the flag that keeps the callback from running
// once that cancel has happened, and the worker, joined when its reply is
// delivered. A reply that never is - no loop ran again - leaves it detached.
struct InFlight
{
    ~InFlight()
    {
        if (worker.joinable())
            worker.detach();
    }

    DownloadProgress progress;
    ResponseCallback callback;
    std::atomic<bool> cancelled {false};

    Threads::Mutex workerMutex;
    std::thread worker;
};

using InFlightPtr = std::shared_ptr<InFlight>;

// Owns every request from the moment it starts until its callback has run,
// so callers hold nothing, free nothing, and cannot outlive their own reply
// without saying so.
class AsyncRequests
{
public:
    InFlightPtr add(const ResponseCallback& callback)
    {
        auto entry = std::make_shared<InFlight>();
        entry->callback = callback;

        auto lock = Threads::ScopedLock(mutex);
        running.add(entry);

        return entry;
    }

    void remove(const InFlightPtr& entry)
    {
        auto lock = Threads::ScopedLock(mutex);
        running.removeAllMatches(entry);
    }

    void cancelAll()
    {
        auto lock = Threads::ScopedLock(mutex);

        for (const auto& entry: running)
        {
            entry->cancelled.store(true);
            entry->progress.cancel.store(true);
        }

        running.clear();
    }

private:
    Threads::Mutex mutex;
    Vector<InFlightPtr> running;
};

AsyncRequests& getAsyncRequests()
{
    return Singleton::getImmortal<AsyncRequests>();
}

Response performCatching(const PerformFn& perform, const Request& req)
{
    try
    {
        return perform(req);
    }
    catch (const std::exception& e)
    {
        auto response = Response();
        response.error = e.what();
        return response;
    }
}

// The worker posted the reply as its last act, so this waits only for it to
// exit - but that exit runs thread-local destructors, OpenSSL's among them,
// and a callback that lets the program end would otherwise race them against
// the exit handlers that free what they touch.
void joinWorker(InFlight& entry)
{
    auto lock = Threads::ScopedLock(entry.workerMutex);

    if (entry.worker.joinable())
        entry.worker.join();
}

void deliver(const InFlightPtr& entry, const Response& response)
{
    joinWorker(*entry);

    if (entry->cancelled.load())
        return;

    entry->callback(response);
    getAsyncRequests().remove(entry);
}

void start(const Request& req,
           const PerformFn& perform,
           const ResponseCallback& callback)
{
    auto entry = getAsyncRequests().add(callback);

    auto work = [entry, req, perform]
    {
        auto prepared = req;
        prepared.progress = &entry->progress;

        auto response = performCatching(perform, prepared);

        // Queued whether or not a loop is running yet: both backends buffer
        // until one is, so a request that beats the caller back to the loop
        // is delivered rather than dropped.
        auto onMessageThread = [entry, response] { deliver(entry, response); };
        Threads::callAsync(onMessageThread);
    };

    // Under the lock deliver() takes, so the reply cannot be handled before
    // the thread it has to join has been stored.
    auto lock = Threads::ScopedLock(entry->workerMutex);
    entry->worker = std::thread(work);
}
} // namespace

void asyncRequest(const Request& req, const ResponseCallback& callback)
{
    auto perform = [](const Request& prepared) { return prepared.perform(); };
    start(req, perform, callback);
}

void asyncDownload(const DownloadRequest& req, const ResponseCallback& callback)
{
    auto filePath = req.filePath;

    auto perform = [filePath](const Request& prepared)
    {
        if (filePath.empty())
        {
            auto response = Response();
            response.error = "No destination file path";
            return response;
        }

        return prepared.downloadTo(filePath);
    };

    start(req, perform, callback);
}

void cancelAllAsyncRequests()
{
    Threads::assertMainThread();
    getAsyncRequests().cancelAll();
}

} // namespace eacp::HTTP
