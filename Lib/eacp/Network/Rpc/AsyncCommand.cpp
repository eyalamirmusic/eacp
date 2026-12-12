#include "AsyncCommand.h"

#include <eacp/Core/Threads/Thread.h>

namespace eacp::Rpc
{
// With no threads to run it on, launch() runs a worker-thread command on a
// later turn of the main thread's loop, as MainThreadDeferred does.
void runOnWorkerThread(Callback work)
{
    Threads::launch(work, {.name = "RPC Worker"});
}

void resolveWith(Threads::Async<Miro::Json::Value> work, Miro::Resolve completion)
{
    work.then([completion](Miro::Json::Value value) { completion(value, nullptr); },
              [completion](const std::string& error)
              { completion(Miro::Json::Value {}, &error); });
}
} // namespace eacp::Rpc
