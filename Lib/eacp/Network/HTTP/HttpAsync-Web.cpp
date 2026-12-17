#include "HttpProtocol.h"
#include "HttpWeb.h"

#include <eacp/Core/Threads/EventLoop.h>

#include <memory>

// fetch() is asynchronous already, so there is no worker: only the registry
// cancelAllAsyncRequests needs.
namespace eacp::HTTP
{
namespace
{
// The progress block is the caller's when the request carries one, else the
// entry's own.
struct WebAsyncRequest
{
    ResponseCallback callback = [](const Response&) {};
    DownloadProgress ownProgress;
    DownloadProgress* progress = &ownProgress;
    bool cancelled = false;
};

using WebAsyncRequestPtr = std::shared_ptr<WebAsyncRequest>;

Vector<WebAsyncRequestPtr>& webAsyncRequests()
{
    static auto requests = Vector<WebAsyncRequestPtr> {};
    return requests;
}

WebAsyncRequestPtr addWebAsyncRequest(const Request& req,
                                      const ResponseCallback& callback)
{
    auto entry = std::make_shared<WebAsyncRequest>();
    entry->callback = callback;

    if (req.progress != nullptr)
        entry->progress = req.progress;

    webAsyncRequests().add(entry);
    return entry;
}

WebHttpDone deliverWebAsync(const WebAsyncRequestPtr& entry)
{
    return [entry](const Response& response)
    {
        if (entry->cancelled)
            return;

        webAsyncRequests().removeAllMatches(entry);
        entry->callback(response);
    };
}

// The entry's progress block is how a cancel reaches the transfer.
Request preparedWebAsync(const Request& req, WebAsyncRequest& entry)
{
    auto prepared = req;
    buildMultipartBody(prepared);
    prepared.progress = entry.progress;
    return prepared;
}
} // namespace

void asyncRequest(const Request& req, const ResponseCallback& callback)
{
    auto entry = addWebAsyncRequest(req, callback);
    startWebRequest(preparedWebAsync(req, *entry), deliverWebAsync(entry));
}

void asyncStreamingRequest(const Request& req,
                           const ResponseStreamCallbacks& callbacks,
                           const ResponseCallback& onFinished)
{
    auto entry = addWebAsyncRequest(req, onFinished);
    auto unlessCancelled = ResponseStreamCallbacks();

    unlessCancelled.onHead = [entry, callbacks](const ResponseHead& head)
    {
        if (!entry->cancelled)
            callbacks.onHead(head);
    };

    unlessCancelled.onBodyPiece = [entry, callbacks](std::string_view piece)
    {
        if (!entry->cancelled)
            callbacks.onBodyPiece(piece);
    };

    startWebStreamingRequest(
        preparedWebAsync(req, *entry), unlessCancelled, deliverWebAsync(entry));
}

void asyncDownload(const DownloadRequest& req, const ResponseCallback& callback)
{
    auto entry = addWebAsyncRequest(req, callback);
    auto deliver = deliverWebAsync(entry);

    if (req.filePath.empty())
    {
        auto response = Response {};
        response.error = "No destination file path";
        Threads::callAsync([deliver, response] { deliver(response); });
        return;
    }

    auto prepared = req;
    prepared.progress = entry->progress;
    startWebDownload(prepared, req.filePath, deliver);
}

void cancelAllAsyncRequests()
{
    for (const auto& entry: webAsyncRequests())
    {
        entry->cancelled = true;
        entry->progress->cancel.store(true);
    }

    webAsyncRequests().clear();
}
} // namespace eacp::HTTP
