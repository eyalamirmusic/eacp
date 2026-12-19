#pragma once

#include "HttpStream.h"

#include <functional>

namespace eacp::HTTP
{
using WebHttpDone = std::function<void(Response)>;

// Returns at once; done runs on a later turn of the main loop. The caller
// builds any multipart body first.
void startWebRequest(const Request& req, WebHttpDone done);

void startWebStreamingRequest(const Request& req,
                              const ResponseStreamCallbacks& callbacks,
                              const WebHttpDone& done);

// Sets DownloadProgress::done before done runs.
void startWebDownload(const Request& req,
                      const std::string& filePath,
                      WebHttpDone done);

bool webHttpCanBlock();
} // namespace eacp::HTTP
