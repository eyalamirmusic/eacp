#include "HttpStream.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Singleton.h>
#include <eacp/Core/Utils/Time.h>

#include <atomic>
#include <memory>

namespace eacp::HTTP
{

namespace
{
struct InFlight;
using InFlightPtr = std::shared_ptr<InFlight>;
using PerformFn = std::function<Response(const Request&, const InFlightPtr&)>;

// One request in flight: the callback waiting on the message thread, the
// progress block the worker writes into - the caller's when the request
// carries one, else its own; either way how a cancel reaches a transfer
// already under way - the flag that keeps the callback from running once that
// cancel has happened, and the worker, joined when its reply is delivered. A
// reply that never is - no loop ran again - leaves it detached.
struct InFlight
{
    ~InFlight() { worker.detach(); }

    DownloadProgress ownProgress;
    DownloadProgress* progress = &ownProgress;
    ResponseCallback callback;
    std::atomic<bool> cancelled {false};

    Threads::Mutex workerMutex;
    Threads::Thread worker {{.name = "HTTP Async"}};
};

// Owns every request from the moment it starts until its callback has run,
// so callers hold nothing, free nothing, and cannot outlive their own reply
// without saying so.
class AsyncRequests
{
public:
    InFlightPtr add(const ResponseCallback& callback, DownloadProgress* progress)
    {
        auto entry = std::make_shared<InFlight>();
        entry->callback = callback;

        if (progress != nullptr)
            entry->progress = progress;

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
            entry->progress->cancel.store(true);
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

Response performCatching(const PerformFn& perform,
                         const Request& req,
                         const InFlightPtr& entry)
{
    try
    {
        return perform(req, entry);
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
    auto entry = getAsyncRequests().add(callback, req.progress);

    auto work = [entry, req, perform]
    {
        auto prepared = req;
        prepared.progress = entry->progress;

        auto response = performCatching(perform, prepared, entry);

        // Queued whether or not a loop is running yet: both backends buffer
        // until one is, so a request that beats the caller back to the loop
        // is delivered rather than dropped.
        auto onMessageThread = [entry, response] { deliver(entry, response); };
        Threads::callAsync(onMessageThread);
    };

    // Under the lock deliver() takes, so the reply cannot be handled before
    // the thread it has to join has been stored.
    auto lock = Threads::ScopedLock(entry->workerMutex);
    entry->worker.start(work);
}

constexpr auto mostUndeliveredStreamBytes = std::size_t {1024 * 1024};
constexpr auto streamCancelCheckInterval = Time::MS {25};

// A streamed request's callbacks, shared by everything it posts to the
// message thread, and the bytes posted there but not yet delivered, which
// the worker keeps under a bound by waiting for the message thread to take
// them. A cancel ends the wait, which looks for one every few milliseconds.
class StreamDelivery
{
public:
    StreamDelivery(const ResponseStreamCallbacks& callbacksToUse,
                   const InFlightPtr& entryToUse)
        : callbacks(callbacksToUse)
        , entry(entryToUse)
    {
    }

    // False once the request has been cancelled.
    bool waitForRoom()
    {
        auto lock = Threads::ScopedLock(mutex);

        while (undelivered >= mostUndeliveredStreamBytes && !isCancelled())
            drained.waitFor(lock, streamCancelCheckInterval);

        return !isCancelled();
    }

    void hold(std::size_t bytes)
    {
        auto lock = Threads::ScopedLock(mutex);
        undelivered += bytes;
    }

    void release(std::size_t bytes)
    {
        auto lock = Threads::ScopedLock(mutex);
        undelivered -= bytes;
        drained.notifyAll();
    }

    void deliverHead(const ResponseHead& head) const
    {
        if (!entry->cancelled.load())
            callbacks.onHead(head);
    }

    void deliverPiece(std::string_view piece) const
    {
        if (!entry->cancelled.load())
            callbacks.onBodyPiece(piece);
    }

private:
    bool isCancelled() const
    {
        return entry->cancelled.load() || entry->progress->cancel.load();
    }

    ResponseStreamCallbacks callbacks;
    InFlightPtr entry;
    Threads::Mutex mutex;
    Threads::ConditionVariable drained;
    std::size_t undelivered = 0;
};

using StreamDeliveryPtr = std::shared_ptr<StreamDelivery>;

// A piece on its way to the message thread, counted against the bound until
// it has been delivered or dropped with the queue that held it.
class QueuedStreamPiece
{
public:
    QueuedStreamPiece(const StreamDeliveryPtr& deliveryToUse, std::string_view piece)
        : delivery(deliveryToUse)
        , bytes(piece)
    {
        delivery->hold(bytes.size());
    }

    ~QueuedStreamPiece() { delivery->release(bytes.size()); }

    QueuedStreamPiece(const QueuedStreamPiece&) = delete;
    QueuedStreamPiece& operator=(const QueuedStreamPiece&) = delete;

    void deliver() const { delivery->deliverPiece(bytes); }

private:
    StreamDeliveryPtr delivery;
    std::string bytes;
};

ResponseStreamCallbacks postedToMessageThread(const StreamDeliveryPtr& delivery)
{
    auto posted = ResponseStreamCallbacks();

    posted.onHead = [delivery](const ResponseHead& head)
    {
        auto deliverHead = [delivery, head] { delivery->deliverHead(head); };
        Threads::callAsync(deliverHead);
    };

    posted.onBodyPiece = [delivery](std::string_view piece)
    {
        if (!delivery->waitForRoom())
            return;

        auto queued = std::make_shared<QueuedStreamPiece>(delivery, piece);
        auto deliverPiece = [queued] { queued->deliver(); };
        Threads::callAsync(deliverPiece);
    };

    return posted;
}
} // namespace

void asyncRequest(const Request& req, const ResponseCallback& callback)
{
    auto perform = [](const Request& prepared, const InFlightPtr&)
    { return prepared.perform(); };

    start(req, perform, callback);
}

void asyncStreamingRequest(const Request& req,
                           const ResponseStreamCallbacks& callbacks,
                           const ResponseCallback& onFinished)
{
    auto perform = [callbacks](const Request& prepared, const InFlightPtr& entry)
    {
        auto delivery = std::make_shared<StreamDelivery>(callbacks, entry);
        auto posted = postedToMessageThread(delivery);
        return performStreaming(prepared, posted);
    };

    start(req, perform, onFinished);
}

void asyncDownload(const DownloadRequest& req, const ResponseCallback& callback)
{
    auto filePath = req.filePath;

    auto perform = [filePath](const Request& prepared, const InFlightPtr&)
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
