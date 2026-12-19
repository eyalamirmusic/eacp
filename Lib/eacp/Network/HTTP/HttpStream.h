#pragma once

#include "HttpAsync.h"

namespace eacp::HTTP
{

struct ResponseHead
{
    int statusCode = 0;
    std::map<std::string, std::string> headers;
};

// onHead once, then onBodyPiece per piece as it arrives. Neither may throw.
struct ResponseStreamCallbacks
{
    std::function<void(const ResponseHead&)> onHead = [](const ResponseHead&) {};
    std::function<void(std::string_view)> onBodyPiece = [](std::string_view) {};
};

// The callbacks run one at a time on a transfer thread, all before this
// returns; the returned Response has empty content.
Response performStreaming(const Request& req,
                          const ResponseStreamCallbacks& callbacks);

// False on Android, where the whole body arrives as one piece at the end.
bool streamsResponseBodies();

// The head, every piece and then onFinished run in order on the message
// thread. cancelAllAsyncRequests stops every callback still to come.
void asyncStreamingRequest(const Request& req,
                           const ResponseStreamCallbacks& callbacks,
                           const ResponseCallback& onFinished);

} // namespace eacp::HTTP
