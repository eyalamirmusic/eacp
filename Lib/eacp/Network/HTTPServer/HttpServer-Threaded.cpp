#include "HttpServer.h"
#include "HttpServerDispatcher.h"

#include "../HTTP/HttpProtocol.h"
#include "../TCP/Listener.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>

#include <atomic>

namespace eacp::HTTP
{

namespace
{

constexpr auto httpServerLostWakeupBackstop = Time::MS {100};

constexpr auto httpServerReadChunk = 4096;
constexpr auto streamingBodyReadChunk = 64 * 1024;

TCP::Timeouts httpServerTimeouts()
{
    return {httpServerLostWakeupBackstop, httpServerLostWakeupBackstop};
}

} // namespace

struct Server::Impl
{
    explicit Impl(ServerOptions opts)
        : options(opts)
    {
    }

    ~Impl();

    bool start(int port, RequestHandler h, StreamingRouteFinder finder);
    void stop();

    void acceptLoop();
    void handleConnection(TCP::Connection connection);
    std::optional<std::string> receiveFromPeer(TCP::Connection& connection,
                                               int maxBytes);
    std::optional<Request>
        readRequest(TCP::Connection& connection,
                    RequestParser& parser,
                    std::optional<StreamingExchangeHandler>& streamingHandler);
    void dispatchRequest(TCP::Connection connection, Request request);
    void serveStreamingConnection(TCP::Connection& connection,
                                  const Request& head,
                                  std::string bytesAfterHeaders,
                                  const StreamingExchangeHandler& streamingHandler);

    bool beginReading(TCP::Connection& connection);
    void endReading(TCP::Connection& connection);
    void interruptReading();

    ServerOptions options;
    OwningPointer<Dispatcher> dispatcher;
    std::optional<TCP::Listener> listener;
    RequestHandler handler;
    StreamingRouteFinder findStreamingRoute;
    Threads::Thread acceptThread {{.name = "HTTP Accept"}};
    std::atomic<bool> running {false};

    Threads::Mutex clientMutex;
    Vector<Threads::Thread> clientThreads;
    Vector<TCP::Connection*> reading;
};

Server::Server(ServerOptions options)
    : impl(makeOwned<Impl>(options))
{
}

Server::~Server() = default;

bool Server::startListening(int port,
                            RequestHandler handler,
                            StreamingRouteFinder findStreamingRoute)
{
    return impl->start(port, std::move(handler), std::move(findStreamingRoute));
}

void Server::stop()
{
    impl->stop();
}

int Server::boundPort() const
{
    return impl->listener.has_value() ? (int) impl->listener->port() : -1;
}

Server::Impl::~Impl()
{
    stop();
}

bool Server::Impl::start(int port, RequestHandler h, StreamingRouteFinder finder)
{
    if (listener.has_value())
        return false;

    try
    {
        listener = TCP::Listener::bind(
            (std::uint16_t) port, httpServerTimeouts(), options.bindTo);
    }
    catch (const TCP::Error&)
    {
        return false;
    }

    handler = std::move(h);
    findStreamingRoute = std::move(finder);
    dispatcher = makeDispatcher(options);
    running = true;
    acceptThread.start([this] { acceptLoop(); });
    return true;
}

void Server::Impl::stop()
{
    interruptReading();

    if (listener.has_value())
        listener->interrupt();

    acceptThread.join();

    listener.reset();

    auto threadsToJoin = Vector<Threads::Thread>();
    {
        auto lock = Threads::ScopedLock(clientMutex);
        threadsToJoin = std::move(clientThreads);
    }
    for (auto& t: threadsToJoin)
        t.join();

    if (dispatcher)
        dispatcher->shutdown();
}

void Server::Impl::acceptLoop()
{
    while (running)
    {
        auto peer = std::optional<TCP::Connection>();

        try
        {
            peer = listener->accept();
        }
        catch (const TCP::TimeoutError&)
        {
            continue;
        }
        catch (const TCP::Error&)
        {
            return;
        }

        auto lock = Threads::ScopedLock(clientMutex);
        auto connection = std::make_shared<TCP::Connection>(std::move(*peer));
        clientThreads.emplace_back([this, connection]
                                   { handleConnection(std::move(*connection)); },
                                   Threads::ThreadOptions {.name = "HTTP Client"});
    }
}

void Server::Impl::dispatchRequest(TCP::Connection connection, Request request)
{
    connection.setIoTimeout({});
    auto peer = std::make_shared<TCP::Connection>(std::move(connection));

    auto sendReplyAndClose = [peer](const Response& res)
    {
        try
        {
            sendResponse(res,
                         [&peer](std::string_view bytes) { peer->send(bytes); });
        }
        catch (const TCP::Error&)
        {
        }

        peer->close();
    };

    dispatcher->dispatch(
        DispatchTask {std::move(request), handler, std::move(sendReplyAndClose)});
}

bool Server::Impl::beginReading(TCP::Connection& connection)
{
    auto lock = Threads::ScopedLock(clientMutex);

    if (!running)
        return false;

    reading.add(&connection);
    return true;
}

void Server::Impl::endReading(TCP::Connection& connection)
{
    auto isThisOne = [&connection](TCP::Connection* candidate)
    { return candidate == &connection; };

    auto lock = Threads::ScopedLock(clientMutex);
    reading.eraseIf(isThisOne);
}

void Server::Impl::interruptReading()
{
    auto lock = Threads::ScopedLock(clientMutex);
    running = false;

    for (auto* connection: reading)
        connection->interrupt();
}

void Server::Impl::handleConnection(TCP::Connection connection)
{
    if (!beginReading(connection))
        return;

    auto parser = RequestParser();
    auto streamingHandler = std::optional<StreamingExchangeHandler>();
    auto request = readRequest(connection, parser, streamingHandler);

    if (request.has_value() && streamingHandler.has_value())
    {
        serveStreamingConnection(
            connection, *request, parser.takeBytesAfterHeaders(), *streamingHandler);
        return;
    }

    endReading(connection);

    if (request.has_value())
        dispatchRequest(std::move(connection), std::move(*request));
}

void Server::Impl::serveStreamingConnection(
    TCP::Connection& connection,
    const Request& head,
    std::string bytesAfterHeaders,
    const StreamingExchangeHandler& streamingHandler)
{
    auto peer = PeerStream();
    peer.alreadyReceived = std::move(bytesAfterHeaders);
    peer.receiveMore = [this, &connection]
    { return receiveFromPeer(connection, streamingBodyReadChunk).value_or(""); };
    peer.send = [&connection](std::string_view bytes) { connection.send(bytes); };
    peer.prepareToReply = [&connection]
    {
        connection.setIoTimeout({});
        connection.sendSmallWritesWithoutDelay();
    };

    auto response = std::optional<Response>();

    try
    {
        response = serveStreamingRequest(streamingHandler, head, std::move(peer));
    }
    catch (const TCP::Error&)
    {
        endReading(connection);
        return;
    }

    endReading(connection);
    connection.setIoTimeout({});

    try
    {
        if (response.has_value())
            sendResponse(*response,
                         [&connection](std::string_view bytes)
                         { connection.send(bytes); });
    }
    catch (const TCP::Error&)
    {
    }

    connection.close();
}

std::optional<std::string> Server::Impl::receiveFromPeer(TCP::Connection& connection,
                                                         int maxBytes)
{
    while (true)
    {
        try
        {
            auto chunk = connection.receive(maxBytes);

            if (chunk.empty())
                return std::nullopt;

            return chunk;
        }
        catch (const TCP::TimeoutError&)
        {
            if (!running)
                return std::nullopt;
        }
        catch (const TCP::Error&)
        {
            return std::nullopt;
        }
    }
}

std::optional<Request> Server::Impl::readRequest(
    TCP::Connection& connection,
    RequestParser& parser,
    std::optional<StreamingExchangeHandler>& streamingHandler)
{
    auto hasLookedForStreamingRoute = false;

    while (true)
    {
        auto chunk = receiveFromPeer(connection, httpServerReadChunk);

        if (!chunk.has_value())
            return std::nullopt;

        auto state = parser.feed(chunk->data(), (int) chunk->size());

        if (state == RequestParser::State::Invalid)
            return std::nullopt;

        if (parser.hasHeaders() && !hasLookedForStreamingRoute)
        {
            hasLookedForStreamingRoute = true;
            streamingHandler = findStreamingRoute(parser.request());
        }

        if (state == RequestParser::State::Ready || streamingHandler.has_value())
        {
            auto request = std::move(parser.request());
            request.remoteAddr = connection.address().host;
            request.remotePort = connection.address().port;

            if (streamingHandler.has_value())
                request.body.clear();

            return request;
        }
    }
}

} // namespace eacp::HTTP
