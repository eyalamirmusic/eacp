#include "Common.h"
#include <eacp/Core/Threads/Mutex.h>
#include <filesystem>
#include <fstream>
#include <algorithm>

using namespace nano;
using eacp::Vector;
using eacp::HTTP::Request;
using eacp::HTTP::Response;
using eacp::HTTP::Server;
using eacp::HTTP::ServerOptions;
using eacp::HTTP::ServerThreadingMode;
using eacp::Threads::callAsync;
using eacp::Threads::stopEventLoop;

namespace
{
struct ServerExchange
{
    Request received;
    bool handlerCalled = false;
    Response clientResponse;
    bool completed = false;
};

void performServerExchange(Server& server,
                           const Request& clientRequest,
                           ServerExchange& out)
{
    auto worker = eacp::Threads::Thread();

    auto stopped = eacp::Threads::runEventLoopFor(
        eacp::Time::MS {5000},
        [&]
        {
            worker.start(
                [&]
                {
                    out.clientResponse = clientRequest.perform();
                    callAsync([] { stopEventLoop(); });
                });
        });

    worker.join();
    out.completed = stopped;
    server.stop();
}

struct ParallelExchange
{
    Vector<Response> responses;
    bool completed = false;
};

void performParallelExchange(Server& server,
                             const Vector<Request>& requests,
                             ParallelExchange& out,
                             eacp::Time::MS timeout = eacp::Time::MS {10000})
{
    auto n = requests.size();
    out.responses.assign(n, Response());

    auto remaining = std::make_shared<std::atomic<int>>(n);
    auto workers = Vector<eacp::Threads::Thread>();
    workers.reserve(n);

    auto stopped = eacp::Threads::runEventLoopFor(
        timeout,
        [&]
        {
            for (auto i = 0; i < n; ++i)
            {
                workers.emplace_back(
                    [&, i]
                    {
                        out.responses[i] = eacp::HTTP::httpRequest(requests[i]);
                        if (remaining->fetch_sub(1) == 1)
                            callAsync([] { stopEventLoop(); });
                    });
            }
        });

    for (auto& w: workers)
        w.join();

    out.completed = stopped;
    server.stop();
}
} // namespace

auto tListenSucceeds = test("HttpServer/listenReturnsTrueOnFreshPort") = []
{
    auto server = Server();
    auto port = 0;
    auto ok = server.listen(0, [](const Request&) { return Response(); });
    check(ok);
    port = server.boundPort();
};

auto tListenOnNamedAddress =
    test("HttpServer/listenOnANamedAddressAnswersThere") = []
{
    constexpr auto loopbackAddress = "127.0.0.1";
    constexpr auto answer = "here";

    auto options = ServerOptions();
    options.bindAddress = loopbackAddress;

    auto server = Server(options);
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request&)
                            {
                                ex.handlerCalled = true;
                                auto res = Response();
                                res.content = answer;
                                return res;
                            });
    check(ok);

    auto url = std::string("http://") + loopbackAddress + ":"
               + std::to_string(server.boundPort()) + "/";
    performServerExchange(server, Request(url), ex);

    check(ex.completed);
    check(ex.handlerCalled);
    check(ex.clientResponse.content == answer);
};

auto tListenOnUnparsableAddress =
    test("HttpServer/listenFailsOnAnAddressThatDoesNotParse") = []
{
    auto options = ServerOptions();
    options.bindAddress = "not-an-address";

    auto server = Server(options);
    check(!server.listen(0, [](const Request&) { return Response(); }));
};

auto tListenTwiceFails = test("HttpServer/listenTwiceOnSameInstanceFails") = []
{
    auto server = Server();
    auto port = 0;
    check(server.listen(0, [](const Request&) { return Response(); }));
    check(!server.listen(0, [](const Request&) { return Response(); }));
};

auto tStopAllowsRelisten = test("HttpServer/stopAllowsRelisten") = []
{
    auto server = Server();
    auto port = 0;
    check(server.listen(0, [](const Request&) { return Response(); }));
    server.stop();
    check(server.listen(0, [](const Request&) { return Response(); }));
};

auto tHandlerReceivesGet = test("HttpServer/handlerReceivesGetRequest") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request& req)
                            {
                                ex.received = req;
                                ex.handlerCalled = true;
                                auto res = Response();
                                res.statusCode = 200;
                                res.content = "hello";
                                return res;
                            });
    check(ok);
    port = server.boundPort();

    performServerExchange(server, Request(baseUrl(port) + "/ping"), ex);

    check(ex.completed);
    check(ex.handlerCalled);
    check(ex.received.type == "GET");
    check(ex.received.url == "/ping");
    check(ex.clientResponse.statusCode == 200);
    check(ex.clientResponse.content == "hello");
};

auto tHandlerReceivesPostBody = test("HttpServer/handlerReceivesPostBody") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request& req)
                            {
                                ex.received = req;
                                ex.handlerCalled = true;
                                auto res = Response();
                                res.statusCode = 201;
                                res.content = "created";
                                return res;
                            });
    check(ok);
    port = server.boundPort();

    auto clientReq =
        Request::post(baseUrl(port) + "/items", "{\"name\":\"widget\"}");
    clientReq.headers["Content-Type"] = "application/json";

    performServerExchange(server, clientReq, ex);

    check(ex.completed);
    check(ex.received.type == "POST");
    check(ex.received.url == "/items");
    check(ex.received.body == "{\"name\":\"widget\"}");
    check(ex.clientResponse.statusCode == 201);
    check(ex.clientResponse.content == "created");
};

auto tHandlerReceivesHeaders = test("HttpServer/handlerReceivesCustomHeaders") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request& req)
                            {
                                ex.received = req;
                                ex.handlerCalled = true;
                                auto res = Response();
                                res.statusCode = 200;
                                return res;
                            });
    check(ok);
    port = server.boundPort();

    auto clientReq = Request(baseUrl(port) + "/h");
    clientReq.headers["X-Custom-Header"] = "abc123";

    performServerExchange(server, clientReq, ex);

    check(ex.completed);
    check(ex.received.headers["X-Custom-Header"] == "abc123");
};

auto tResponseHeadersForwarded =
    test("HttpServer/responseHeadersAreForwardedToClient") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request&)
                            {
                                auto res = Response();
                                res.statusCode = 200;
                                res.content = "{}";
                                res.headers["Content-Type"] = "application/json";
                                res.headers["X-Server-Tag"] = "eacp-test";
                                return res;
                            });
    check(ok);
    port = server.boundPort();

    performServerExchange(server, Request(baseUrl(port) + "/json"), ex);

    check(ex.completed);
    check(ex.clientResponse.statusCode == 200);
    check(ex.clientResponse.content == "{}");
    check(ex.clientResponse.headers["Content-Type"] == "application/json");
    check(ex.clientResponse.headers["X-Server-Tag"] == "eacp-test");
};

auto tMultipleResponseHeadersRoundTrip =
    test("HttpServer/multipleResponseHeadersRoundTripToClient") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request&)
                            {
                                auto res = Response();
                                res.statusCode = 200;
                                res.headers["X-Trace-Id"] = "abc-123";
                                res.headers["X-Build"] = "v42";
                                res.headers["Cache-Control"] = "no-store";
                                return res;
                            });
    check(ok);
    port = server.boundPort();

    performServerExchange(server, Request(baseUrl(port) + "/multi"), ex);

    check(ex.completed);
    check(ex.clientResponse.statusCode == 200);
    check(ex.clientResponse.headers["X-Trace-Id"] == "abc-123");
    check(ex.clientResponse.headers["X-Build"] == "v42");
    check(ex.clientResponse.headers["Cache-Control"] == "no-store");
};

auto tDefaultStatusIs200 = test("HttpServer/responseWithoutStatusDefaultsTo200") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request&)
                            {
                                auto res = Response();
                                res.content = "ok";
                                return res;
                            });
    check(ok);
    port = server.boundPort();

    performServerExchange(server, Request(baseUrl(port) + "/"), ex);

    check(ex.completed);
    check(ex.clientResponse.statusCode == 200);
    check(ex.clientResponse.content == "ok");
};

auto tNotFoundStatus = test("HttpServer/handlerCanReturnNotFound") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request&)
                            {
                                auto res = Response();
                                res.statusCode = 404;
                                res.content = "missing";
                                return res;
                            });
    check(ok);
    port = server.boundPort();

    performServerExchange(server, Request(baseUrl(port) + "/x"), ex);

    check(ex.completed);
    check(ex.clientResponse.statusCode == 404);
    check(ex.clientResponse.content == "missing");
};

auto tHandlerReceivesQueryParams =
    test("HttpServer/handlerReceivesParsedQueryParams") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request& req)
                            {
                                ex.received = req;
                                ex.handlerCalled = true;
                                return Response();
                            });
    check(ok);
    port = server.boundPort();

    performServerExchange(
        server, Request(baseUrl(port) + "/search?q=hello%20world&limit=10"), ex);

    check(ex.completed);
    check(ex.handlerCalled);
    check(ex.received.params.size() == 2);
    check(ex.received.params["q"] == "hello world");
    check(ex.received.params["limit"] == "10");
};

auto tHandlerReceivesEmptyParamsForNoQuery =
    test("HttpServer/handlerHasEmptyParamsWhenNoQuery") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request& req)
                            {
                                ex.received = req;
                                ex.handlerCalled = true;
                                return Response();
                            });
    check(ok);
    port = server.boundPort();

    performServerExchange(server, Request(baseUrl(port) + "/plain"), ex);

    check(ex.completed);
    check(ex.handlerCalled);
    check(ex.received.params.empty());
};

auto tHandlerReceivesRemoteAddr =
    test("HttpServer/handlerReceivesRemoteAddrAndPort") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    auto ok = server.listen(0,
                            [&](const Request& req)
                            {
                                ex.received = req;
                                ex.handlerCalled = true;
                                return Response();
                            });
    check(ok);
    port = server.boundPort();

    performServerExchange(server, Request(baseUrl(port) + "/who"), ex);

    check(ex.completed);
    check(ex.handlerCalled);
    check(ex.received.remoteAddr == "127.0.0.1");
    check(ex.received.remotePort > 0);
    check(ex.received.remotePort != port);
};

auto tEventLoopModeSerializesHandlers =
    test("HttpServer/eventLoopModeSerializesHandlerInvocations") = []
{
    auto opts = ServerOptions {};
    opts.threading = ServerThreadingMode::EventLoop;
    auto server = Server(opts);
    auto port = 0;

    auto inFlight = std::atomic<int> {0};
    auto maxInFlight = std::atomic<int> {0};

    auto ok = server.listen(port,
                            [&](const Request&)
                            {
                                auto cur = inFlight.fetch_add(1) + 1;
                                auto m = maxInFlight.load();
                                while (cur > m
                                       && !maxInFlight.compare_exchange_weak(m, cur))
                                {
                                }
                                eacp::Time::sleepMS(20);
                                inFlight.fetch_sub(1);

                                auto res = Response();
                                res.statusCode = 200;
                                res.content = "ok";
                                return res;
                            });
    check(ok);
    port = server.boundPort();

    auto requests = Vector<Request>();
    for (auto i = 0; i < 4; ++i)
        requests.emplace_back(baseUrl(port) + "/p");

    auto out = ParallelExchange();
    performParallelExchange(server, requests, out);

    check(out.completed);
    check(maxInFlight.load() == 1);
    check(out.responses.size() == 4);
    for (auto& r: out.responses)
    {
        check(r.statusCode == 200);
        check(r.content == "ok");
    }
};

auto tThreadPoolModeRunsHandlersInParallel =
    test("HttpServer/threadPoolModeRunsHandlersInParallel") = []
{
    auto opts = ServerOptions {};
    opts.threading = ServerThreadingMode::ThreadPool;
    opts.threadPoolSize = 4;
    auto server = Server(opts);
    auto port = 0;

    auto barrierCount = std::atomic<int> {0};
    auto allArrived = std::atomic<bool> {false};

    auto ok =
        server.listen(port,
                      [&](const Request&)
                      {
                          barrierCount.fetch_add(1);

                          auto deadline =
                              eacp::Time::Deadline {eacp::Time::MS {2000}};
                          while (barrierCount.load() < 4 && !deadline.expired())
                              eacp::Time::sleepMS(2);

                          if (barrierCount.load() >= 4)
                              allArrived.store(true);

                          auto res = Response();
                          res.statusCode = 200;
                          res.content = "ok";
                          return res;
                      });
    check(ok);
    port = server.boundPort();

    auto requests = Vector<Request>();
    for (auto i = 0; i < 4; ++i)
        requests.emplace_back(baseUrl(port) + "/q");

    auto out = ParallelExchange();
    performParallelExchange(server, requests, out);

    check(out.completed);
    check(allArrived.load());
    check(out.responses.size() == 4);
    for (auto& r: out.responses)
    {
        check(r.statusCode == 200);
        check(r.content == "ok");
    }
};

auto tThreadPoolModeAssignsDistinctRemotePorts =
    test("HttpServer/threadPoolModeAssignsDistinctRemotePortsPerClient") = []
{
    auto opts = ServerOptions {};
    opts.threading = ServerThreadingMode::ThreadPool;
    opts.threadPoolSize = 4;
    auto server = Server(opts);
    auto port = 0;

    constexpr auto clients = 4;

    auto remotePortsMutex = eacp::Threads::Mutex();
    auto remotePorts = Vector<int>();
    auto arrived = std::atomic<int> {0};
    auto allOpenAtOnce = std::atomic<bool> {false};

    // The server closes each connection once it has answered, and a closed
    // client's port is free for the next connect, so ports are only distinct
    // among connections open together: every handler holds its connection
    // until all of them have arrived.
    auto holdUntilAllArrive = [&](const Request& req)
    {
        {
            auto lock = eacp::Threads::ScopedLock(remotePortsMutex);
            remotePorts.push_back(req.remotePort);
        }

        arrived.fetch_add(1);
        auto deadline = eacp::Time::Deadline {eacp::Time::MS {10000}};
        while (arrived.load() < clients && !deadline.expired())
            eacp::Time::sleepMS(1);

        if (arrived.load() >= clients)
            allOpenAtOnce.store(true);

        auto res = Response();
        res.statusCode = 200;
        res.content = "ok";
        return res;
    };

    auto ok = server.listen(0, holdUntilAllArrive);
    check(ok);
    port = server.boundPort();

    auto requests = Vector<Request>();
    for (auto i = 0; i < clients; ++i)
        requests.emplace_back(baseUrl(port) + "/multi");

    auto out = ParallelExchange();
    performParallelExchange(server, requests, out);

    check(out.completed);
    check(allOpenAtOnce.load());
    check(out.responses.size() == clients);
    for (auto& r: out.responses)
        check(r.statusCode == 200);

    auto lock = eacp::Threads::ScopedLock(remotePortsMutex);
    check(remotePorts.size() == clients);
    for (auto p: remotePorts)
        check(p > 0 && p != port);
    auto sorted = remotePorts;
    sorted.sort();
    check(std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end());
};

namespace
{
eacp::TCP::Connection connectRaw(int port)
{
    return eacp::TCP::Connection::connect({"127.0.0.1", (std::uint16_t) port});
}

// Runs stop() on a helper thread and waits for it with a deadline, closing
// the client socket afterwards so a server wedged in recv() unblocks and the
// test fails instead of hanging.
bool stopCompletesWithin(Server& server,
                         eacp::TCP::Connection& client,
                         eacp::Time::MS timeout)
{
    auto stopFinished = std::atomic<bool> {false};
    auto stopper = eacp::Threads::Thread(
        [&]
        {
            server.stop();
            stopFinished = true;
        });

    auto deadline = eacp::Time::Deadline {timeout};
    while (!stopFinished.load() && !deadline.expired())
        eacp::Time::sleepMS(10);

    auto completed = stopFinished.load();
    client.close();
    stopper.join();
    return completed;
}
} // namespace

auto tStopNotBlockedByIdleConnection =
    test("HttpServer/stopReturnsPromptlyWithIdleConnectionOpen") = []
{
    auto server = Server();
    check(server.listen(0, [](const Request&) { return Response(); }));

    auto idle = connectRaw(server.boundPort());
    eacp::Threads::runEventLoopFor(eacp::Time::MS {50}, [] {});

    check(stopCompletesWithin(server, idle, eacp::Time::MS {3000}));
};

auto tStopNotBlockedByPartialRequest =
    test("HttpServer/stopReturnsPromptlyWithPartialRequestPending") = []
{
    auto server = Server();
    check(server.listen(0, [](const Request&) { return Response(); }));

    auto client = connectRaw(server.boundPort());
    client.send("GET /pending HTTP/1.1\r\nHost: 127.0.0.1\r\n");
    eacp::Threads::runEventLoopFor(eacp::Time::MS {50}, [] {});

    check(stopCompletesWithin(server, client, eacp::Time::MS {3000}));
};

auto tSlowClientNotDroppedByRecvTimeout =
    test("HttpServer/slowClientPausingBetweenChunksStillGetsServed") = []
{
    auto server = Server();
    check(server.listen(0,
                        [](const Request&)
                        {
                            auto res = Response();
                            res.statusCode = 200;
                            res.content = "slow-ok";
                            return res;
                        }));
    auto port = server.boundPort();

    auto response = std::string();
    auto worker = eacp::Threads::Thread();

    auto stopped = eacp::Threads::runEventLoopFor(
        eacp::Time::MS {5000},
        [&]
        {
            worker.start(
                [&]
                {
                    try
                    {
                        auto client = connectRaw(port);
                        client.send("GET /slow HTTP/1.1\r\nHost: 127.0.0.1\r\n");
                        // Comfortably past the 100ms SO_RCVTIMEO the server
                        // arms on an idle connection, which is what must not
                        // drop the client.
                        eacp::Time::sleepMS(150);
                        client.send("Connection: close\r\n\r\n");

                        while (true)
                        {
                            auto chunk = client.receive();
                            if (chunk.empty())
                                break;
                            response += chunk;
                        }
                    }
                    catch (const eacp::TCP::Error&)
                    {
                    }
                    callAsync([] { stopEventLoop(); });
                });
        });

    worker.join();
    check(stopped);
    check(response.rfind("HTTP/1.1 200", 0) == 0);
    check(response.find("slow-ok") != std::string::npos);
    server.stop();
};

using eacp::HTTP::Error;
using eacp::HTTP::throwError;

auto tErrorStatusAndMessage =
    test("HttpError/constructorFromStatusAndMessageBuildsPlainTextResponse") = []
{
    auto err = Error(418, "I'm a teapot");
    check(err.statusCode == 418);
    check(std::string(err.what()) == "I'm a teapot");
    check(err.response.statusCode == 418);
    check(err.response.content == "I'm a teapot");
    check(err.response.headers["Content-Type"] == "text/plain");
};

auto tErrorFromResponse = test("HttpError/constructorFromResponsePreservesIt") = []
{
    auto res = Response();
    res.statusCode = 422;
    res.content = "{\"x\":1}";
    res.headers["Content-Type"] = "application/json";

    auto err = Error(res);
    check(err.statusCode == 422);
    check(err.response.statusCode == 422);
    check(err.response.content == "{\"x\":1}");
    check(err.response.headers["Content-Type"] == "application/json");
};

auto tThrowErrorThrowsErrorWithStatus =
    test("HttpError/throwErrorThrowsErrorCarryingStatus") = []
{
    auto caught = false;
    try
    {
        throwError("nope", 401);
    }
    catch (const Error& e)
    {
        caught = true;
        check(e.statusCode == 401);
        check(std::string(e.what()) == "nope");
    }
    check(caught);
};

auto tThrowErrorDefaultStatusIs400 = test("HttpError/throwErrorDefaultsTo400") = []
{
    auto caught = false;
    try
    {
        throwError("bad");
    }
    catch (const Error& e)
    {
        caught = true;
        check(e.statusCode == 400);
    }
    check(caught);
};

auto tRouterDispatchesGet = test("HttpServer/routerDispatchesGetRoute") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    server.get("/ping",
               [&](const Request& req)
               {
                   ex.received = req;
                   ex.handlerCalled = true;
                   auto res = Response();
                   res.statusCode = 200;
                   res.content = "pong";
                   return res;
               });

    check(server.listen(0));
    port = server.boundPort();
    performServerExchange(server, Request(baseUrl(port) + "/ping"), ex);

    check(ex.completed);
    check(ex.handlerCalled);
    check(ex.received.type == "GET");
    check(ex.clientResponse.statusCode == 200);
    check(ex.clientResponse.content == "pong");
};

auto tRouterDispatchesPost = test("HttpServer/routerDispatchesPostRoute") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    server.post("/items",
                [&](const Request& req)
                {
                    ex.received = req;
                    ex.handlerCalled = true;
                    auto res = Response();
                    res.statusCode = 201;
                    res.content = "made";
                    return res;
                });

    check(server.listen(0));
    port = server.boundPort();
    performServerExchange(
        server, Request::post(baseUrl(port) + "/items", "body"), ex);

    check(ex.completed);
    check(ex.received.type == "POST");
    check(ex.received.body == "body");
    check(ex.clientResponse.statusCode == 201);
    check(ex.clientResponse.content == "made");
};

auto tRouterMethodAndPathAreBothMatched =
    test("HttpServer/routerSeparatesByMethodAndPath") = []
{
    auto server = Server();
    auto port = 0;

    auto getCalls = std::atomic<int> {0};
    auto postCalls = std::atomic<int> {0};

    server.get("/x",
               [&](const Request&)
               {
                   getCalls.fetch_add(1);
                   auto res = Response();
                   res.statusCode = 200;
                   res.content = "g";
                   return res;
               });
    server.post("/x",
                [&](const Request&)
                {
                    postCalls.fetch_add(1);
                    auto res = Response();
                    res.statusCode = 200;
                    res.content = "p";
                    return res;
                });

    check(server.listen(0));
    port = server.boundPort();

    auto requests = Vector<Request>();
    requests.emplace_back(baseUrl(port) + "/x");
    requests.emplace_back(Request::post(baseUrl(port) + "/x", ""));

    auto out = ParallelExchange();
    performParallelExchange(server, requests, out);

    check(out.completed);
    check(getCalls.load() == 1);
    check(postCalls.load() == 1);

    auto bodies = Vector<std::string>();
    for (auto& r: out.responses)
        bodies.push_back(r.content);
    bodies.sort();
    check(bodies[0] == "g");
    check(bodies[1] == "p");
};

auto tRouterUnknownReturns404 = test("HttpServer/routerReturns404WhenNoMatch") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    server.get("/exists",
               [](const Request&)
               {
                   auto r = Response();
                   r.statusCode = 200;
                   return r;
               });

    check(server.listen(0));
    port = server.boundPort();
    performServerExchange(server, Request(baseUrl(port) + "/missing"), ex);

    check(ex.completed);
    check(ex.clientResponse.statusCode == 404);
    check(ex.clientResponse.content == "Not Found");
};

auto tRouterStripsQueryString =
    test("HttpServer/routerMatchesPathIgnoringQueryString") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    server.get("/search",
               [&](const Request& req)
               {
                   ex.received = req;
                   ex.handlerCalled = true;
                   auto res = Response();
                   res.statusCode = 200;
                   res.content = "ok";
                   return res;
               });

    check(server.listen(0));
    port = server.boundPort();
    performServerExchange(
        server, Request(baseUrl(port) + "/search?q=cat&limit=5"), ex);

    check(ex.completed);
    check(ex.handlerCalled);
    check(ex.received.params["q"] == "cat");
    check(ex.received.params["limit"] == "5");
    check(ex.clientResponse.statusCode == 200);
};

auto tRouterCatchesError = test("HttpServer/routerConvertsErrorToItsResponse") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    server.get("/fail",
               [](const Request&) -> Response { throwError("not allowed", 403); });

    check(server.listen(0));
    port = server.boundPort();
    performServerExchange(server, Request(baseUrl(port) + "/fail"), ex);

    check(ex.completed);
    check(ex.clientResponse.statusCode == 403);
    check(ex.clientResponse.content == "not allowed");
};

auto tRouterCatchesErrorWithCustomResponse =
    test("HttpServer/routerForwardsErrorPrebuiltResponse") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    server.get("/fail",
               [](const Request&) -> Response
               {
                   auto res = Response();
                   res.statusCode = 451;
                   res.content = "{\"why\":\"legal\"}";
                   res.headers["Content-Type"] = "application/json";
                   throw Error(std::move(res));
               });

    check(server.listen(0));
    port = server.boundPort();
    performServerExchange(server, Request(baseUrl(port) + "/fail"), ex);

    check(ex.completed);
    check(ex.clientResponse.statusCode == 451);
    check(ex.clientResponse.content == "{\"why\":\"legal\"}");
};

auto tRouterCatchesUnknownExceptionAs500 =
    test("HttpServer/routerConvertsUnknownExceptionTo500") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    server.get("/boom",
               [](const Request&) -> Response
               { throw std::runtime_error("kaboom"); });

    check(server.listen(0));
    port = server.boundPort();
    performServerExchange(server, Request(baseUrl(port) + "/boom"), ex);

    check(ex.completed);
    check(ex.clientResponse.statusCode == 500);
    check(ex.clientResponse.content == "kaboom");
};

auto tListenWithoutHandlerStartsServer =
    test("HttpServer/listenWithoutHandlerStartsServer") = []
{
    auto server = Server();
    auto port = 0;
    check(server.listen(0));
    port = server.boundPort();
    server.stop();
};

auto tAddRouteRegistersCustomMethod =
    test("HttpServer/addRouteRegistersArbitraryMethod") = []
{
    auto server = Server();
    auto port = 0;
    auto ex = ServerExchange();

    server.addRoute("PATCH",
                    "/r",
                    [&](const Request& req)
                    {
                        ex.received = req;
                        ex.handlerCalled = true;
                        auto res = Response();
                        res.statusCode = 200;
                        res.content = "patched";
                        return res;
                    });

    check(server.listen(0));
    port = server.boundPort();

    auto clientReq = Request(baseUrl(port) + "/r");
    clientReq.type = "PATCH";
    performServerExchange(server, clientReq, ex);

    check(ex.completed);
    check(ex.handlerCalled);
    check(ex.received.type == "PATCH");
    check(ex.clientResponse.statusCode == 200);
    check(ex.clientResponse.content == "patched");
};

// Discord's shape: a payload_json form field beside file parts, one of them
// rendered in memory rather than read off disk.
auto tHandlerReceivesInMemoryFilePart =
    test("HttpServer/multipartCarriesInMemoryFileBytes") = []
{
    auto server = Server();
    auto ex = ServerExchange();

    check(server.listen(0,
                        [&](const Request& req)
                        {
                            ex.received = req;
                            ex.handlerCalled = true;
                            auto res = Response();
                            res.statusCode = 200;
                            return res;
                        }));

    auto req = Request(baseUrl(server.boundPort()) + "/upload");
    req.addFormField("payload_json", "{\"content\":\"hi\"}");
    req.addFileBytes("files[0]", "chart.png", "\x89PNG rendered bytes", "image/png");

    performServerExchange(server, req, ex);

    check(ex.completed);
    check(ex.handlerCalled);
    check(ex.received.type == "POST");

    auto contentType = ex.received.getHeader("Content-Type");
    check(contentType.find("multipart/form-data; boundary=") == 0);

    const auto& body = ex.received.body;
    check(body.find("name=\"payload_json\"") != std::string::npos);
    check(body.find("{\"content\":\"hi\"}") != std::string::npos);
    check(body.find("name=\"files[0]\"; filename=\"chart.png\"")
          != std::string::npos);
    check(body.find("Content-Type: image/png") != std::string::npos);
    check(body.find("\x89PNG rendered bytes") != std::string::npos);
};

// A file part that names a path still reads it at send time, so the two kinds
// of part travel side by side in one body.
auto tHandlerReceivesFilePartFromDisk =
    test("HttpServer/multipartReadsFilePartFromDisk") = []
{
    auto path = (std::filesystem::temp_directory_path() / "eacp-multipart-part.txt")
                    .string();
    {
        auto out = std::ofstream {path, std::ios::binary};
        out << "bytes off disk";
    }

    auto server = Server();
    auto ex = ServerExchange();

    check(server.listen(0,
                        [&](const Request& req)
                        {
                            ex.received = req;
                            ex.handlerCalled = true;
                            return Response();
                        }));

    auto req = Request(baseUrl(server.boundPort()) + "/upload");
    req.addFileField("files[0]", path, "text/plain");
    req.addFileBytes("files[1]", "memo.txt", "bytes from memory", "text/plain");

    performServerExchange(server, req, ex);
    std::filesystem::remove(path);

    check(ex.completed);
    check(ex.handlerCalled);

    const auto& body = ex.received.body;
    check(body.find("filename=\"eacp-multipart-part.txt\"") != std::string::npos);
    check(body.find("bytes off disk") != std::string::npos);
    check(body.find("filename=\"memo.txt\"") != std::string::npos);
    check(body.find("bytes from memory") != std::string::npos);
};
