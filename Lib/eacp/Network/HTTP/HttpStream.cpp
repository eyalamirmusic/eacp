#include "HttpProtocol.h"

#include <stdexcept>

namespace eacp::HTTP
{

Response performStreaming(const Request& req,
                          const ResponseStreamCallbacks& callbacks)
{
    auto prepared = req;
    buildMultipartBody(prepared);

    try
    {
        return streamResponseFrom(prepared, callbacks);
    }
    catch (const std::exception& e)
    {
        auto response = Response();
        response.error = e.what();
        return response;
    }
}

} // namespace eacp::HTTP
