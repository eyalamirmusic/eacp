#include "OnlineResourceInternal.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Thread.h>

namespace eacp
{
bool onlineResourceFetchCanBlock()
{
    return true;
}

void runOnlineResourceFetch(
    std::function<std::optional<OnlineResource::Result>()> prepare,
    HTTP::Request request,
    std::string partPath,
    std::function<OnlineResource::Result(const HTTP::Response&)> complete,
    std::function<void(OnlineResource::Result)> deliver)
{
    Threads::launch(
        [prepare = std::move(prepare),
         request = std::move(request),
         partPath = std::move(partPath),
         complete = std::move(complete),
         deliver = std::move(deliver)]
        {
            auto early = prepare();
            auto result =
                early ? std::move(*early) : complete(request.downloadTo(partPath));

            Threads::callAsync([deliver, output = std::move(result)]() mutable
                               { deliver(std::move(output)); });
        },
        {.name = "Resource Fetch", .joinAtShutdown = false});
}
} // namespace eacp
