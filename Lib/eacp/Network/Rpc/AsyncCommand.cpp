#include "AsyncCommand.h"

#include <eacp/Core/Threads/Thread.h>

namespace eacp::Rpc
{
void runOnWorkerThread(Callback work)
{
    Threads::startDetached(work, {.name = "RPC Worker"});
}

void resolveWith(Threads::Async<Miro::Json::Value> work, Miro::Resolve completion)
{
    work.then([completion](Miro::Json::Value value) { completion(value, nullptr); },
              [completion](const std::string& error)
              { completion(Miro::Json::Value {}, &error); });
}
} // namespace eacp::Rpc
