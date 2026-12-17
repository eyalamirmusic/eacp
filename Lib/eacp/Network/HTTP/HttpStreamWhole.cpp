#include "HttpProtocol.h"

namespace eacp::HTTP
{

Response streamResponseFrom(const Request& req,
                            const ResponseStreamCallbacks& callbacks)
{
    auto response = httpRequest(req);

    if (!response.error.empty())
        return response;

    callbacks.onHead(ResponseHead {response.statusCode, response.headers});

    if (!response.content.empty())
        callbacks.onBodyPiece(response.content);

    response.content.clear();
    return response;
}

bool streamsResponseBodies()
{
    return false;
}

} // namespace eacp::HTTP
