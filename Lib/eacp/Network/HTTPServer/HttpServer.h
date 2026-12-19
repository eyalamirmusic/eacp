#pragma once

#include "../HTTP/HttpStream.h"

#include <stdexcept>

namespace eacp::HTTP
{

using RequestHandler = std::function<Response(const Request&)>;

// The handler runs with only the headers read, and may reject the request
// before reading any of the body.
struct RequestBodyReader
{
    virtual ~RequestBodyReader() = default;

    // Nullopt for a chunked body.
    virtual std::optional<std::int64_t> getDeclaredLength() const = 0;

    // Empty once the whole body has been read. Throws Error with 400 for bad
    // chunk framing or a client that closes early.
    virtual std::string readSome(std::size_t maxBytes) = 0;
};

// Runs on the connection's own thread, blocking while the body arrives.
using StreamingRequestHandler =
    std::function<Response(const Request&, RequestBodyReader&)>;

// Writes are dropped for HEAD and for a 1xx, 204 or 304 status.
struct ResponseBodyWriter
{
    virtual ~ResponseBodyWriter() = default;

    // Replaces Content-Length, Transfer-Encoding and Connection headers. Only
    // the first call counts.
    virtual void begin(const ResponseHead& head) = 0;

    // Sends at once, after an implicit begin with 200. False once the client
    // has gone.
    virtual bool write(std::string_view piece) = 0;
};

// Runs on the connection's own thread with the body read whole. Writing
// nothing replies 200 with an empty body; throwing after a write cuts the
// body short.
using StreamingResponseHandler =
    std::function<void(const Request&, ResponseBodyWriter&)>;

// Returns the reply when the writer was never begun.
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

// Nullopt when the request is to be read whole.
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

    // "/objects/*" matches every path under /objects, not /objects itself.
    // An exact path wins, then the longest wildcard.
    void addRoute(const std::string& method,
                  const std::string& path,
                  RequestHandler handler);

    void get(const std::string& path, RequestHandler handler);
    void post(const std::string& path, RequestHandler handler);
    void put(const std::string& path, RequestHandler handler);
    void del(const std::string& path, RequestHandler handler);

    void addStreamingRoute(const std::string& method,
                           const std::string& path,
                           StreamingRequestHandler handler);

    void addStreamingResponseRoute(const std::string& method,
                                   const std::string& path,
                                   StreamingResponseHandler handler);

    bool listen(int port);

    // Ignores the routes.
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
