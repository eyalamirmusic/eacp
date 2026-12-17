#pragma once

#include "HttpAsync.h"

namespace eacp::HTTP
{

// The status line and headers of a response, without its body.
struct ResponseHead
{
    int statusCode = 0;
    std::map<std::string, std::string> headers;
};

// What a streamed request hands its caller while the response arrives: the
// head of the final response once, then each piece of its body as the network
// delivers it. Neither may throw.
struct ResponseStreamCallbacks
{
    std::function<void(const ResponseHead&)> onHead = [](const ResponseHead&) {};
    std::function<void(std::string_view)> onBodyPiece = [](std::string_view) {};
};

// Performs the request as Request::perform() does, but hands the body to
// onBodyPiece as it arrives instead of keeping it: the Response returned has
// the status, headers and error, and empty content. The callbacks run one at
// a time on a thread of the transfer's, all before this returns. The
// request's progress block cancels it as it cancels perform(). Only Apple
// platforms and Linux stream; elsewhere the whole body arrives as one piece
// once the transfer has finished.
Response performStreaming(const Request& req,
                          const ResponseStreamCallbacks& callbacks);

// performStreaming on a worker thread, with the head, every piece and then
// onFinished delivered in that order on the message thread, as asyncRequest
// delivers its response. cancelAllAsyncRequests stops every callback still to
// come.
void asyncStreamingRequest(const Request& req,
                           const ResponseStreamCallbacks& callbacks,
                           const ResponseCallback& onFinished);

} // namespace eacp::HTTP
