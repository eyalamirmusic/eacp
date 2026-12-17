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
// request's progress block cancels it as it cancels perform(). How the
// network splits the body into pieces is its own business: a piece may hold
// several of the server's writes, or part of one.
//
// A head declaring a body over maxResponseSize fails the request before
// onHead; one with no length that grows past it fails once it does, after
// the pieces before. With neither idleTimeout nor timeout set, a quiet
// stream never times out. Where streamsResponseBodies() is false the whole
// body arrives as one piece once the transfer has finished, and onHead only
// if it succeeded.
Response performStreaming(const Request& req,
                          const ResponseStreamCallbacks& callbacks);

// True where performStreaming hands the body over as it arrives: Apple
// platforms, Windows, Linux and the web; false on Android.
bool streamsResponseBodies();

// performStreaming on a worker thread (on the web, the browser's fetch()),
// with the head, every piece and then onFinished delivered in that order on
// the message thread, as asyncRequest delivers its response. Pieces the
// message thread has yet to take are held to a bound, past which the
// transfer waits for it. cancelAllAsyncRequests stops every callback still to
// come.
void asyncStreamingRequest(const Request& req,
                           const ResponseStreamCallbacks& callbacks,
                           const ResponseCallback& onFinished);

} // namespace eacp::HTTP
