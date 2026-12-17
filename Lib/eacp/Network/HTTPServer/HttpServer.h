#pragma once

#include "../HTTP/HttpStream.h"

#include <stdexcept>

namespace eacp::HTTP
{

using RequestHandler = std::function<Response(const Request&)>;

// The body of a request on a streaming route. The server has read only the
// request line and headers when the handler runs, and the handler pulls the
// body through this, so it can answer 413 or 400 before any of it is read.
struct RequestBodyReader
{
    virtual ~RequestBodyReader() = default;

    // The client's Content-Length, or nullopt for a chunked body.
    virtual std::optional<std::int64_t> getDeclaredLength() const = 0;

    // Up to maxBytes more of the body, decoded from chunks when it is chunked,
    // and empty once the whole body has been read. Throws Error with 400 when
    // the chunk framing is malformed or the client closes before the end.
    virtual std::string readSome(std::size_t maxBytes) = 0;
};

// Runs on the connection's own thread, never through the dispatcher: it
// blocks on the socket for as long as the client takes to send the body.
using StreamingRequestHandler =
    std::function<Response(const Request&, RequestBodyReader&)>;

// The reply on a streamed-response route, which reaches the client as the
// handler writes it: in chunks, or for an HTTP/1.0 client as bytes ended by
// the connection's close. A HEAD request, or a 1xx, 204 or 304 status, gets
// the headers alone, and every write is dropped.
struct ResponseBodyWriter
{
    virtual ~ResponseBodyWriter() = default;

    // Sends the status line and headers at once; a Content-Length,
    // Transfer-Encoding or Connection header in head is replaced. Only the
    // first call counts.
    virtual void begin(const ResponseHead& head) = 0;

    // Sends piece to the client at once as one chunk, after a begin with 200
    // and no headers if there was none. An empty piece sends nothing. False
    // once the client has gone, and every later write is dropped.
    virtual bool write(std::string_view piece) = 0;
};

// Runs on the connection's own thread with the request body read whole. The
// reply ends when the handler returns, as 200 with an empty body if it wrote
// nothing. A handler that throws before writing is answered as a
// whole-response route's would be; one that throws after it ends the body
// without its last chunk, and its client reports the body cut short.
using StreamingResponseHandler =
    std::function<void(const Request&, ResponseBodyWriter&)>;

// How the server runs both kinds of streaming route: the body comes through
// the reader, and the reply goes through the writer, or is the Response
// returned when the writer was never begun.
using StreamingExchangeHandler =
    std::function<Response(const Request&, RequestBodyReader&, ResponseBodyWriter&)>;

enum class ServerThreadingMode
{
    EventLoop,
    ThreadPool,
};

struct ServerOptions
{
    ServerThreadingMode threading = ServerThreadingMode::EventLoop;
    int threadPoolSize = 4;
    BindInterface bindTo = BindInterface::loopback;
};

struct Error : std::runtime_error
{
    Error(int statusCodeToUse, const std::string& message);
    explicit Error(Response responseToSend);

    int statusCode = 500;
    Response response;
};

[[noreturn]] void throwError(const std::string& message, int statusCode = 400);

// Finds the streaming handler for a request whose headers have been read,
// nullopt when the request is to be read whole.
using StreamingRouteFinder =
    std::function<std::optional<StreamingExchangeHandler>(const Request&)>;

template <typename Handler>
struct RouteTable
{
    void add(const std::string& method, const std::string& path, Handler handler);

    std::optional<Handler> find(const std::string& method,
                                const std::string& path) const;

private:
    std::map<std::string, Handler> exact;
    std::map<std::string, Handler> prefixes;
};

extern template struct RouteTable<RequestHandler>;
extern template struct RouteTable<StreamingExchangeHandler>;

struct Server
{
    explicit Server(ServerOptions options = {});
    ~Server();

    // A path ending in "/*" matches every path under it ("/objects/*" takes
    // "/objects/a" and "/objects/a/parts/1", not "/objects"); an exact path
    // wins over a wildcard, and the longest wildcard wins over shorter ones.
    // The handler reads its own path from the request.
    void addRoute(const std::string& method,
                  const std::string& path,
                  RequestHandler handler);

    void get(const std::string& path, RequestHandler handler);
    void post(const std::string& path, RequestHandler handler);
    void put(const std::string& path, RequestHandler handler);
    void del(const std::string& path, RequestHandler handler);

    // The body is read by the handler as it needs it, through the reader.
    void addStreamingRoute(const std::string& method,
                           const std::string& path,
                           StreamingRequestHandler handler);

    // The body is read whole, and the reply is sent as the handler writes it.
    void addStreamingResponseRoute(const std::string& method,
                                   const std::string& path,
                                   StreamingResponseHandler handler);

    // Serves the routes added above. A request whose method and path match a
    // streaming route is streamed; every other request is read whole first.
    bool listen(int port);

    // One handler for every request, each read whole; routes are not used.
    bool listen(int port, RequestHandler handler);

    int boundPort() const;

    void stop();

private:
    RequestHandler buildRouteHandler() const;
    StreamingRouteFinder buildStreamingRouteFinder() const;
    bool startListening(int port,
                        RequestHandler handler,
                        StreamingRouteFinder findStreamingRoute);

    RouteTable<RequestHandler> routes;
    RouteTable<StreamingExchangeHandler> streamingRoutes;

    struct Impl;
    OwningPointer<Impl> impl;
};

} // namespace eacp::HTTP
