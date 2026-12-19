#pragma once

#include "Http.h"

namespace eacp::HTTP
{

using ResponseCallback = std::function<void(const Response&)>;

struct DownloadRequest : Request
{
    DownloadRequest() = default;
    DownloadRequest(const std::string& urlToUse, const std::string& filePathToUse);

    std::string filePath;
};

// The callback runs on the message thread. A progress block must outlive the
// request: until the callback, or after a cancel until the transfer winds down.
void asyncRequest(const Request& req, const ResponseCallback& callback);
void asyncDownload(const DownloadRequest& req, const ResponseCallback& callback);

// No callback runs after this.
void cancelAllAsyncRequests();

} // namespace eacp::HTTP
