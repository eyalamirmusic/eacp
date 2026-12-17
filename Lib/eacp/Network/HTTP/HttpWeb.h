#pragma once

#include "HttpStream.h"

#include <functional>

// The web's HTTP client underneath everything else on the web: the async
// calls and OnlineResource sit on these, and the blocking backend seam waits
// for them where the executable can suspend.
namespace eacp::HTTP
{
using WebHttpDone = std::function<void(Response)>;

// Starts the request and returns at once; done gets the response, body in
// memory, on a later turn of the main thread's loop. The request is sent as
// given: Request::perform's multipart preparation is the caller's.
void startWebRequest(const Request& req, WebHttpDone done);

// The same, handing the head and each body chunk to callbacks on later turns
// of the loop as they arrive, then done a response with no content.
void startWebStreamingRequest(const Request& req,
                              const ResponseStreamCallbacks& callbacks,
                              const WebHttpDone& done);

// The same, downloading to filePath with Request::resumeDownload honoured as
// downloadFile does, and DownloadProgress::done set before done is called.
void startWebDownload(const Request& req,
                      const std::string& filePath,
                      WebHttpDone done);

// Whether the main thread can suspend here for a blocking call: in an
// executable that links eacp-core-nested-pump (and so -sJSPI), on main()'s own
// stack rather than in a handler the browser calls directly.
bool webHttpCanBlock();
} // namespace eacp::HTTP
