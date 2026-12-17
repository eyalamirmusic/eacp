#include "HttpServer.h"
#include "HttpServerDispatcher.h"
#include "ResponseBuilders.h"

namespace eacp::HTTP
{

template <typename Handler>
void RouteTable<Handler>::add(const std::string& method,
                              const std::string& path,
                              Handler handler)
{
    constexpr auto wildcardSuffix = std::string_view("/*");

    if (path.ends_with(wildcardSuffix))
        prefixes[method + " " + path.substr(0, path.size() - 1)] =
            std::move(handler);
    else
        exact[method + " " + path] = std::move(handler);
}

template <typename Handler>
std::optional<Handler> RouteTable<Handler>::find(const std::string& method,
                                                 const std::string& path) const
{
    auto key = method + " " + path;

    if (auto match = exact.find(key); match != exact.end())
        return match->second;

    auto longestMatch = std::optional<Handler>();
    auto longestLength = std::size_t {0};

    for (const auto& [prefix, handler]: prefixes)
    {
        if (key.starts_with(prefix) && key.size() > prefix.size()
            && prefix.size() > longestLength)
        {
            longestMatch = handler;
            longestLength = prefix.size();
        }
    }

    return longestMatch;
}

template struct RouteTable<RequestHandler>;
template struct RouteTable<StreamingExchangeHandler>;

namespace
{
Response handleRouteMatch(const RouteTable<RequestHandler>& routes,
                          const Request& req)
{
    try
    {
        auto match = routes.find(req.type, req.pathWithoutQuery());

        if (!match)
            return makePlainTextResponse(404, "Not Found");

        return (*match)(req);
    }
    catch (const Error& e)
    {
        return e.response;
    }
    catch (const std::exception& e)
    {
        return makePlainTextResponse(500, e.what());
    }
}

std::string readWholeBody(RequestBodyReader& body)
{
    constexpr auto bodyReadSize = std::size_t {64 * 1024};
    auto whole = std::string();

    while (true)
    {
        auto piece = body.readSome(bodyReadSize);

        if (piece.empty())
            return whole;

        whole.append(piece);
    }
}
} // namespace

Error::Error(int statusCodeToUse, const std::string& message)
    : std::runtime_error(message)
    , statusCode(statusCodeToUse)
    , response(makePlainTextResponse(statusCodeToUse, message))
{
}

Error::Error(Response responseToSend)
    : std::runtime_error(responseToSend.content)
    , statusCode(responseToSend.statusCode)
    , response(std::move(responseToSend))
{
}

void throwError(const std::string& message, int statusCode)
{
    throw Error(statusCode, message);
}

void Server::addRoute(const std::string& method,
                      const std::string& path,
                      RequestHandler handler)
{
    routes.add(method, path, std::move(handler));
}

void Server::addStreamingRoute(const std::string& method,
                               const std::string& path,
                               StreamingRequestHandler handler)
{
    auto readsThroughTheReader =
        [handler = std::move(handler)](
            const Request& head, RequestBodyReader& body, ResponseBodyWriter&)
    { return handler(head, body); };

    streamingRoutes.add(method, path, std::move(readsThroughTheReader));
}

void Server::addStreamingResponseRoute(const std::string& method,
                                       const std::string& path,
                                       StreamingResponseHandler handler)
{
    constexpr auto statusOk = 200;

    auto writesThroughTheWriter =
        [handler = std::move(handler)](
            const Request& head, RequestBodyReader& body, ResponseBodyWriter& reply)
    {
        auto whole = head;
        whole.body = readWholeBody(body);
        handler(whole, reply);
        reply.begin(ResponseHead {.statusCode = statusOk, .headers = {}});
        return Response();
    };

    streamingRoutes.add(method, path, std::move(writesThroughTheWriter));
}

void Server::get(const std::string& path, RequestHandler handler)
{
    addRoute("GET", path, std::move(handler));
}

void Server::post(const std::string& path, RequestHandler handler)
{
    addRoute("POST", path, std::move(handler));
}

void Server::put(const std::string& path, RequestHandler handler)
{
    addRoute("PUT", path, std::move(handler));
}

void Server::del(const std::string& path, RequestHandler handler)
{
    addRoute("DELETE", path, std::move(handler));
}

bool Server::listen(int port)
{
    return startListening(port, buildRouteHandler(), buildStreamingRouteFinder());
}

bool Server::listen(int port, RequestHandler handler)
{
    auto findsNoStreamingRoute = [](const Request&)
    { return std::optional<StreamingExchangeHandler>(); };

    return startListening(port, std::move(handler), findsNoStreamingRoute);
}

RequestHandler Server::buildRouteHandler() const
{
    auto routesCopy = routes;

    return [routesCopy](const Request& req) -> Response
    { return handleRouteMatch(routesCopy, req); };
}

StreamingRouteFinder Server::buildStreamingRouteFinder() const
{
    auto routesCopy = streamingRoutes;

    return [routesCopy](const Request& req)
    { return routesCopy.find(req.type, req.pathWithoutQuery()); };
}

std::optional<Response> serveStreamingRequest(const StreamingExchangeHandler& handler,
                                              const Request& head,
                                              PeerStream peer)
{
    auto reply = ChunkedResponseWriter(peer);
    auto errorResponse = Response();

    try
    {
        auto body = StreamingBodyDecoder(head, std::move(peer));
        auto response = handler(head, body, reply);

        if (!reply.hasBegun())
            return response;

        reply.finish();
        return std::nullopt;
    }
    catch (const Error& e)
    {
        errorResponse = e.response;
    }
    catch (const std::exception& e)
    {
        errorResponse = makePlainTextResponse(500, e.what());
    }

    if (!reply.hasBegun())
        return errorResponse;

    reply.abandon();
    return std::nullopt;
}

} // namespace eacp::HTTP
