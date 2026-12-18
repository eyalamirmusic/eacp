#pragma once

#include "../Common.h"

#include <eacp/Core/Threads/Async.h>

#include <Miro/Bridge.h>
#include <Miro/Reflect.h>

namespace eacp::Rpc
{

// Without threads, runs on a later turn of the main loop.
void runOnWorkerThread(Callback work);

enum class CommandExecution
{
    // A later main-thread tick.
    MainThreadDeferred,

    // The handler runs concurrently with the main thread.
    WorkerThread
};

// invoke must call the Miro::Resolve it is handed once. The Async settles
// on the main thread.
template <typename Invoke>
Threads::Async<Miro::Json::Value> runCommand(CommandExecution mode, Invoke invoke)
{
    auto promise = Threads::AsyncPromise<Miro::Json::Value> {};

    auto settleOnMainThread =
        [promise](const Miro::Json::Value& result, const std::string* error)
    {
        if (error != nullptr)
        {
            auto message = *error;
            Threads::callAsync([promise, message] { promise.reject(message); });
        }
        else
        {
            auto value = result;
            Threads::callAsync([promise, value] { promise.resolve(value); });
        }
    };

    if (mode == CommandExecution::WorkerThread)
        runOnWorkerThread([work = std::move(invoke), settleOnMainThread]() mutable
                          { work(settleOnMainThread); });
    else
        Threads::callAsync([work = std::move(invoke), settleOnMainThread]() mutable
                           { work(settleOnMainThread); });

    return promise.get();
}

void resolveWith(Threads::Async<Miro::Json::Value> work, Miro::Resolve completion);

// A deserialization failure rejects.
template <typename Res>
Threads::Async<Res> mapJson(Threads::Async<Miro::Json::Value> work)
{
    auto promise = Threads::AsyncPromise<Res> {};

    work.then(
        [promise](const Miro::Json::Value& value)
        {
            try
            {
                promise.resolve(Miro::createFromJSON<Res>(value));
            }
            catch (const std::exception& e)
            {
                promise.reject(e.what());
            }
        },
        [promise](const std::string& error) { promise.reject(error); });

    return promise.get();
}

} // namespace eacp::Rpc
