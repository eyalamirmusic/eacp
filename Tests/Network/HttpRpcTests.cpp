#include "Common.h"
#include <eacp/Network/HTTPRpc/RpcClient.h>
#include <eacp/Network/HTTPRpc/RpcServer.h>

using namespace nano;
using eacp::HTTP::Error;
using eacp::HTTP::Request;
using eacp::HTTP::Response;
namespace Rpc = eacp::HTTP::Rpc;

namespace
{
struct RpcGreetReply
{
    GreetResponse result;
    MIRO_REFLECT(result)
};

struct RpcErrorReply
{
    std::string error;
    MIRO_REFLECT(error)
};

std::string rpcErrorOf(const Response& res)
{
    return Miro::createFromJSONString<RpcErrorReply>(res.content).error;
}

GreetResponse rpcGreet(const GreetRequest& req)
{
    if (req.name.empty())
        eacp::HTTP::throwError("name must not be empty");
    return {.greeting = "Hello, " + req.name + "!"};
}

GreetResponse boom(const GreetRequest&)
{
    throw std::runtime_error("kaboom");
}

} // namespace

auto tRpcDispatchesTypedHandler =
    test("HttpRpc/serverDispatchesTypedHandlerAndReturnsResult") = []
{
    auto httpServer = eacp::HTTP::Server();
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};
    bridge.on<GreetRequest, GreetResponse>("greet", &rpcGreet);

    auto ok = httpServer.listen(0);
    check(ok);

    auto exchange = Exchange();
    auto clientReq =
        Request::post(urlOf(httpServer, "/rpc"),
                      R"({"command":"greet","payload":{"name":"World"}})");
    clientReq.headers["Content-Type"] = "application/json";

    performExchange(httpServer, clientReq, exchange);

    check(exchange.completed);
    check(exchange.clientResponse.statusCode == 200);

    auto reply =
        Miro::createFromJSONString<RpcGreetReply>(exchange.clientResponse.content);
    check(reply.result.greeting == "Hello, World!");
};

auto tRpcUnknownCommandReturns404 =
    test("HttpRpc/serverReturns404OnUnknownCommand") = []
{
    auto httpServer = eacp::HTTP::Server();
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};

    auto ok = httpServer.listen(0);
    check(ok);

    auto exchange = Exchange();
    auto clientReq = Request::post(urlOf(httpServer, "/rpc"),
                                   R"({"command":"missing","payload":{}})");
    clientReq.headers["Content-Type"] = "application/json";

    performExchange(httpServer, clientReq, exchange);

    check(exchange.completed);
    check(exchange.clientResponse.statusCode == 404);
    check(!rpcErrorOf(exchange.clientResponse).empty());
};

auto tRpcHttpErrorPropagatesStatus =
    test("HttpRpc/serverPropagatesHttpErrorStatus") = []
{
    auto httpServer = eacp::HTTP::Server();
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};
    bridge.on<GreetRequest, GreetResponse>("greet", &rpcGreet);

    auto ok = httpServer.listen(0);
    check(ok);

    auto exchange = Exchange();
    auto clientReq = Request::post(urlOf(httpServer, "/rpc"),
                                   R"({"command":"greet","payload":{"name":""}})");
    clientReq.headers["Content-Type"] = "application/json";

    performExchange(httpServer, clientReq, exchange);

    check(exchange.completed);
    check(exchange.clientResponse.statusCode == 400);
    check(eacp::Strings::contains(rpcErrorOf(exchange.clientResponse),
                                  "name must not be empty"));
};

auto tRpcUnexpectedExceptionReturns500 =
    test("HttpRpc/serverReturns500OnUnexpectedException") = []
{
    auto httpServer = eacp::HTTP::Server();
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};
    bridge.on<GreetRequest, GreetResponse>("boom", &boom);

    auto ok = httpServer.listen(0);
    check(ok);

    auto exchange = Exchange();
    auto clientReq = Request::post(urlOf(httpServer, "/rpc"),
                                   R"({"command":"boom","payload":{"name":"x"}})");
    clientReq.headers["Content-Type"] = "application/json";

    performExchange(httpServer, clientReq, exchange);

    check(exchange.completed);
    check(exchange.clientResponse.statusCode == 500);
    check(eacp::Strings::contains(rpcErrorOf(exchange.clientResponse), "kaboom"));
};

auto tRpcMalformedBodyReturns400 =
    test("HttpRpc/serverReturns400OnMalformedJson") = []
{
    auto httpServer = eacp::HTTP::Server();
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};

    auto ok = httpServer.listen(0);
    check(ok);

    auto exchange = Exchange();
    auto clientReq = Request::post(urlOf(httpServer, "/rpc"), "not-json");
    clientReq.headers["Content-Type"] = "application/json";

    performExchange(httpServer, clientReq, exchange);

    check(exchange.completed);
    check(exchange.clientResponse.statusCode == 400);
    check(rpcErrorOf(exchange.clientResponse).starts_with("Invalid JSON body"));
};

// ---------- Client side ----------

namespace
{

void runWithServer(eacp::HTTP::Server& server,
                   const std::function<void()>& clientWork)
{
    auto stopped = runOffTheLoop(clientWork, eacp::Time::MS {5000});
    server.stop();
    check(stopped);
}

} // namespace

auto tRpcClientRoundTripsTypedCall = test("HttpRpc/clientRoundTripsTypedCall") = []
{
    auto httpServer = eacp::HTTP::Server();
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};
    bridge.on<GreetRequest, GreetResponse>("greet", &rpcGreet);
    auto ok = httpServer.listen(0);
    check(ok);

    auto reply = GreetResponse {};

    runWithServer(httpServer,
                  [&]
                  {
                      auto client = Rpc::Client {urlOf(httpServer, "/rpc")};
                      reply = client.invoke<GreetResponse>(
                          "greet", GreetRequest {.name = "Eyal"});
                  });

    check(reply.greeting == "Hello, Eyal!");
};

auto tRpcClientThrowsOnHandlerError = test("HttpRpc/clientThrowsOnHandlerError") = []
{
    auto httpServer = eacp::HTTP::Server();
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};
    bridge.on<GreetRequest, GreetResponse>("greet", &rpcGreet);
    auto ok = httpServer.listen(0);
    check(ok);

    auto caughtStatus = 0;
    auto caughtMessage = std::string {};

    runWithServer(httpServer,
                  [&]
                  {
                      try
                      {
                          auto client = Rpc::Client {urlOf(httpServer, "/rpc")};
                          (void) client.invoke<GreetResponse>(
                              "greet", GreetRequest {.name = ""});
                      }
                      catch (const Error& e)
                      {
                          caughtStatus = e.statusCode;
                          caughtMessage = e.what();
                      }
                  });

    check(caughtStatus == 400);
    check(eacp::Strings::contains(caughtMessage, "name must not be empty"));
};

auto tRpcClientThrowsOnUnknownCommand =
    test("HttpRpc/clientThrowsOnUnknownCommand") = []
{
    auto httpServer = eacp::HTTP::Server();
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};
    auto ok = httpServer.listen(0);
    check(ok);

    auto caughtStatus = 0;

    runWithServer(httpServer,
                  [&]
                  {
                      try
                      {
                          auto client = Rpc::Client {urlOf(httpServer, "/rpc")};
                          (void) client.invoke<GreetResponse>(
                              "missing", GreetRequest {.name = "x"});
                      }
                      catch (const Error& e)
                      {
                          caughtStatus = e.statusCode;
                      }
                  });

    check(caughtStatus == 404);
};

auto tRpcAsInvokerWorks = test("HttpRpc/asInvokerProducesUsableInvokeCallable") = []
{
    auto httpServer = eacp::HTTP::Server();
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};
    bridge.on<GreetRequest, GreetResponse>("greet", &rpcGreet);
    auto ok = httpServer.listen(0);
    check(ok);

    auto out = std::string {};

    runWithServer(httpServer,
                  [&]
                  {
                      auto client = Rpc::Client {urlOf(httpServer, "/rpc")};
                      auto invoker = client.asInvoker();

                      auto payload = Miro::toJSON(GreetRequest {.name = "Invoker"});
                      auto result = invoker("greet", payload);
                      out = Miro::createFromJSON<GreetResponse>(result).greeting;
                  });

    check(out == "Hello, Invoker!");
};

// ---------- Client timeouts ----------

namespace
{
struct CaughtError
{
    bool thrown = false;
    int statusCode = -1;
    std::string message;
};

CaughtError greetCatchingError(const Rpc::Client& client)
{
    auto caught = CaughtError();

    try
    {
        auto payload = Miro::toJSON(GreetRequest {.name = "x"});
        (void) client.invokeRaw("greet", payload);
    }
    catch (const Error& e)
    {
        caught.thrown = true;
        caught.statusCode = e.statusCode;
        caught.message = e.what();
    }

    return caught;
}

bool mentionsATimeout(const std::string& message)
{
    return eacp::Strings::contains(eacp::Strings::toLower(message), "timed out");
}

GreetResponse slowGreet(const GreetRequest& req)
{
    eacp::Time::sleep(eacp::Time::MS {300});
    return rpcGreet(req);
}

Rpc::ClientOptions timeoutOf(eacp::Time::MS limit)
{
    auto options = Rpc::ClientOptions();
    options.timeout = limit;
    return options;
}
} // namespace

auto tRpcClientOptionsDefaultToUnset =
    test("HttpRpc/clientOptionsDefaultToUnset") = []
{
    auto options = Rpc::ClientOptions();
    check(options.timeout.count == 0);
    check(options.connectTimeout.count == 0);
    check(options.idleTimeout.count == 0);
};

auto tRpcClientTimeoutEndsStalledCall =
    test("HttpRpc/clientTimeoutEndsACallTheServerIsStillWorkingOn") = []
{
    auto httpServer = eacp::HTTP::Server(threadPoolOptions());
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};
    auto stalled = Gate();

    auto stallThenGreet = [&](const GreetRequest& req)
    {
        stalled.wait();
        return rpcGreet(req);
    };

    bridge.on<GreetRequest, GreetResponse>("greet", stallThenGreet);
    check(httpServer.listen(0));

    auto caught = CaughtError();
    auto gaveUpEarly = false;

    runWithServer(httpServer,
                  [&]
                  {
                      auto client = Rpc::Client {urlOf(httpServer, "/rpc"),
                                                 timeoutOf(eacp::Time::MS {200})};

                      auto beforeTheServerReplies =
                          eacp::Time::Deadline {withoutWaitingForTheServer};
                      caught = greetCatchingError(client);
                      gaveUpEarly = !beforeTheServerReplies.expired();
                      stalled.open();
                  });

    check(caught.thrown);
    check(gaveUpEarly);
    check(caught.statusCode == 0);
    check(mentionsATimeout(caught.message));
    check(eacp::Strings::contains(caught.message, "'greet'"));
};

auto tRpcClientGenerousTimeoutCompletes =
    test("HttpRpc/clientTimeoutLongerThanTheCallStillCompletes") = []
{
    auto httpServer = eacp::HTTP::Server(threadPoolOptions());
    auto bridge = Miro::Bridge {};
    auto rpc = Rpc::Server {httpServer, bridge};

    bridge.on<GreetRequest, GreetResponse>("greet", &slowGreet);
    check(httpServer.listen(0));

    auto reply = GreetResponse {};

    runWithServer(httpServer,
                  [&]
                  {
                      auto client = Rpc::Client {urlOf(httpServer, "/rpc"),
                                                 timeoutOf(eacp::Time::MS {4000})};
                      reply = client.invoke<GreetResponse>(
                          "greet", GreetRequest {.name = "Patient"});
                  });

    check(reply.greeting == "Hello, Patient!");
};

auto tRpcClientReportsTransportError =
    test("HttpRpc/clientReportsTheTransportErrorWhenThereIsNoReply") = []
{
    auto caught = CaughtError();

    auto callRefusedPort = [&]
    {
        auto client = Rpc::Client {"http://127.0.0.1:1/rpc"};
        caught = greetCatchingError(client);
    };

    check(runOffTheLoop(callRefusedPort));

    check(caught.thrown);
    check(caught.statusCode == 0);

    auto prefix = std::string("RPC call 'greet' failed: ");
    check(caught.message.starts_with(prefix));
    check(caught.message.size() > prefix.size());
};
