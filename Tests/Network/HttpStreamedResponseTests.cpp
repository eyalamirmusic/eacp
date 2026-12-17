#include "Common.h"

#include <chrono>
#include <thread>

using namespace nano;

namespace HttpStreamedResponseTests
{
using eacp::HTTP::asyncStreamingRequest;
using eacp::HTTP::DownloadProgress;
using eacp::HTTP::performStreaming;
using eacp::HTTP::Request;
using eacp::HTTP::Response;
using eacp::HTTP::ResponseBodyWriter;
using eacp::HTTP::ResponseHead;
using eacp::HTTP::ResponseStreamCallbacks;
using eacp::HTTP::Server;
using Clock = std::chrono::steady_clock;

constexpr auto pieceCount = 4;
constexpr auto pauseBetweenPieces = std::chrono::milliseconds {150};
// NSURLSession drops a response whose error arrives in the same read as its head.
constexpr auto pauseBeforeCuttingShort = pauseBetweenPieces;
constexpr auto statusOk = 200;
constexpr auto statusBadGateway = 502;
constexpr auto eventStreamType = "text/event-stream";
constexpr auto asyncPumpTimeout = eacp::Time::MS {5000};

std::string getEvent(int index)
{
    return eacp::Strings::format("data: event {}\n\n", index);
}

std::string getAllEvents(int count)
{
    auto all = std::string();

    for (auto index = 0; index < count; ++index)
        all.append(getEvent(index));

    return all;
}

ResponseHead getEventStreamHead()
{
    return {.statusCode = statusOk, .headers = {{"Content-Type", eventStreamType}}};
}

struct WrittenPieces
{
    Clock::time_point lastPieceWrittenAt;
};

void writeEventsWithPauses(ResponseBodyWriter& reply, WrittenPieces& written)
{
    reply.begin(getEventStreamHead());

    for (auto index = 0; index < pieceCount; ++index)
    {
        if (index > 0)
            std::this_thread::sleep_for(pauseBetweenPieces);

        if (index == pieceCount - 1)
            written.lastPieceWrittenAt = Clock::now();

        reply.write(getEvent(index));
    }
}

struct ReceivedPieces
{
    ResponseHead head;
    bool hadHeadBeforeFirstPiece = false;
    bool hasHead = false;
    eacp::Vector<std::string> pieces;
    eacp::Vector<Clock::time_point> arrivals;

    std::string getBody() const
    {
        auto body = std::string();

        for (const auto& piece: pieces)
            body.append(piece);

        return body;
    }

    ResponseStreamCallbacks makeCallbacks()
    {
        auto callbacks = ResponseStreamCallbacks();

        callbacks.onHead = [this](const ResponseHead& received)
        {
            head = received;
            hasHead = true;
        };

        callbacks.onBodyPiece = [this](std::string_view piece)
        {
            if (pieces.empty())
                hadHeadBeforeFirstPiece = hasHead;

            pieces.add(std::string(piece));
            arrivals.add(Clock::now());
        };

        return callbacks;
    }
};

std::string getHeader(const ResponseHead& head, const std::string& name)
{
    return eacp::HTTP::findHeaderIgnoringCase(head.headers, name);
}

Response streamOffTheLoop(Server& server,
                          const Request& request,
                          ReceivedPieces& received)
{
    auto response = Response();
    auto callbacks = received.makeCallbacks();
    check(runOffTheLoop([&] { response = performStreaming(request, callbacks); }));
    server.stop();
    return response;
}

void relayUpstream(const std::string& upstreamUrl,
                   const Request& request,
                   ResponseBodyWriter& reply)
{
    auto relayHead = [&reply](const ResponseHead& head)
    {
        auto relayed = ResponseHead {
            .statusCode = head.statusCode,
            .headers = {{"Content-Type", getHeader(head, "Content-Type")}}};
        reply.begin(relayed);
    };

    auto callbacks = ResponseStreamCallbacks();
    callbacks.onHead = relayHead;
    callbacks.onBodyPiece = [&reply](std::string_view piece) { reply.write(piece); };

    auto upstream =
        performStreaming(Request::post(upstreamUrl, request.body), callbacks);

    if (!upstream.error.empty())
        eacp::HTTP::throwError(upstream.error, statusBadGateway);
}

auto tFirstPieceEarly =
    test("HttpStreamedResponse/firstPieceArrivesBeforeTheLastIsWritten") = []
{
    auto written = WrittenPieces();
    auto server = Server();
    server.addStreamingResponseRoute("GET",
                                     "/events",
                                     [&](const Request&, ResponseBodyWriter& reply)
                                     { writeEventsWithPauses(reply, written); });
    check(server.listen(0));

    auto received = ReceivedPieces();
    auto response =
        streamOffTheLoop(server, Request(urlOf(server, "/events")), received);

    check(response.error.empty());
    check(response.statusCode == statusOk);
    check(response.content.empty());
    check(received.hadHeadBeforeFirstPiece);
    check(received.head.statusCode == statusOk);
    check(getHeader(received.head, "Content-Type") == eventStreamType);
    check(received.getBody() == getAllEvents(pieceCount));
    check(received.pieces.size() == pieceCount);
    check(received.arrivals.front() < written.lastPieceWrittenAt);
};

auto tProxyRelays =
    test("HttpStreamedResponse/proxyRelaysEventStreamPiecesAsTheyArrive") = []
{
    auto written = WrittenPieces();
    auto upstream = Server();
    upstream.addStreamingResponseRoute("POST",
                                       "/events",
                                       [&](const Request&, ResponseBodyWriter& reply)
                                       { writeEventsWithPauses(reply, written); });
    check(upstream.listen(0));

    auto upstreamUrl = urlOf(upstream, "/events");
    auto proxy = Server();
    proxy.addStreamingResponseRoute(
        "POST",
        "/relay",
        [&](const Request& request, ResponseBodyWriter& reply)
        { relayUpstream(upstreamUrl, request, reply); });
    check(proxy.listen(0));

    auto received = ReceivedPieces();
    auto response = streamOffTheLoop(
        proxy, Request::post(urlOf(proxy, "/relay"), "{}"), received);
    upstream.stop();

    check(response.error.empty());
    check(response.statusCode == statusOk);
    check(getHeader(received.head, "Content-Type") == eventStreamType);
    check(received.getBody() == getAllEvents(pieceCount));
    check(received.pieces.size() == pieceCount);
    check(received.arrivals.front() < written.lastPieceWrittenAt);
};

auto tCancelMidStream = test("HttpStreamedResponse/cancellingMidStreamEndsIt") = []
{
    auto clientHasCancelled = Gate();
    auto laterWriteReachedClient = true;
    auto server = Server();
    server.addStreamingResponseRoute(
        "GET",
        "/events",
        [&](const Request&, ResponseBodyWriter& reply)
        {
            reply.begin(getEventStreamHead());
            reply.write(getEvent(0));
            clientHasCancelled.wait();
            laterWriteReachedClient = reply.write(getEvent(1));

            for (auto index = 2; index < pieceCount && laterWriteReachedClient;
                 ++index)
            {
                std::this_thread::sleep_for(pauseBetweenPieces);
                laterWriteReachedClient = reply.write(getEvent(index));
            }
        });
    check(server.listen(0));

    auto progress = DownloadProgress();
    auto request = Request(urlOf(server, "/events"));
    request.progress = &progress;

    auto received = ReceivedPieces();
    auto callbacks = received.makeCallbacks();
    auto recordPiece = callbacks.onBodyPiece;
    callbacks.onBodyPiece = [&](std::string_view piece)
    {
        recordPiece(piece);
        progress.cancel = true;
    };

    auto response = Response();
    auto requestTime = std::chrono::milliseconds {};

    check(runOffTheLoop(
        [&]
        {
            auto started = Clock::now();
            response = performStreaming(request, callbacks);
            requestTime = std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::now() - started);
            clientHasCancelled.open();
        }));
    server.stop();

    check(!response.error.empty());
    check(received.pieces.size() == 1);
    check(received.getBody() == getEvent(0));
    check(requestTime.count() < withoutWaitingForTheServer.count);
    check(!laterWriteReachedClient);
};

auto tUpstreamClosesEarly =
    test("HttpStreamedResponse/upstreamClosingEarlyReachesTheClientAsAnError") = []
{
    auto upstream = Server();
    upstream.addStreamingResponseRoute(
        "POST",
        "/events",
        [](const Request&, ResponseBodyWriter& reply)
        {
            reply.begin(getEventStreamHead());
            reply.write(getEvent(0));
            std::this_thread::sleep_for(pauseBeforeCuttingShort);
            throw std::runtime_error("The upstream stopped part-way");
        });
    check(upstream.listen(0));

    auto upstreamUrl = urlOf(upstream, "/events");
    auto proxy = Server();
    proxy.addStreamingResponseRoute(
        "POST",
        "/relay",
        [&](const Request& request, ResponseBodyWriter& reply)
        { relayUpstream(upstreamUrl, request, reply); });
    check(proxy.listen(0));

    auto received = ReceivedPieces();
    auto response = streamOffTheLoop(
        proxy, Request::post(urlOf(proxy, "/relay"), "{}"), received);
    upstream.stop();

    check(!response.error.empty());
    check(received.head.statusCode == statusOk);
    check(received.getBody() == getEvent(0));
};

auto tErrorBeforeWriting =
    test("HttpStreamedResponse/errorBeforeWritingIsAWholeResponse") = []
{
    auto server = Server();
    server.addStreamingResponseRoute(
        "POST",
        "/events",
        [](const Request&, ResponseBodyWriter&)
        { eacp::HTTP::throwError("Not today", statusBadGateway); });
    check(server.listen(0));

    auto received = ReceivedPieces();
    auto response = streamOffTheLoop(
        server, Request::post(urlOf(server, "/events"), "{}"), received);

    check(response.error.empty());
    check(response.statusCode == statusBadGateway);
    check(received.getBody() == "Not today");
};

auto tAsyncOrder = test(
    "HttpStreamedResponse/asyncDeliversHeadPiecesThenTheEndOnTheMessageThread") = []
{
    auto server = Server();
    server.addStreamingResponseRoute(
        "POST",
        "/events",
        [](const Request& request, ResponseBodyWriter& reply)
        {
            reply.begin(getEventStreamHead());

            for (auto index = 0; index < pieceCount; ++index)
                reply.write(request.body + getEvent(index));
        });
    check(server.listen(0));

    auto events = eacp::Vector<std::string>();
    auto body = std::string();
    auto isAlwaysOnMessageThread = true;
    auto hasFinished = false;
    auto finished = Response();

    auto noteThread = [&]
    {
        if (!eacp::Threads::isMainThread())
            isAlwaysOnMessageThread = false;
    };

    auto callbacks = ResponseStreamCallbacks();
    callbacks.onHead = [&](const ResponseHead&)
    {
        noteThread();
        events.add("head");
    };
    callbacks.onBodyPiece = [&](std::string_view piece)
    {
        noteThread();
        events.add("piece");
        body.append(piece);
    };

    auto onFinished = [&](const Response& response)
    {
        noteThread();
        events.add("end");
        finished = response;
        hasFinished = true;
    };

    asyncStreamingRequest(
        Request::post(urlOf(server, "/events"), "echo "), callbacks, onFinished);
    check(eacp::Threads::runEventLoopUntil([&] { return hasFinished; },
                                           asyncPumpTimeout));
    server.stop();

    auto expectedBody = std::string();

    for (auto index = 0; index < pieceCount; ++index)
        expectedBody.append("echo " + getEvent(index));

    check(isAlwaysOnMessageThread);
    check(finished.error.empty());
    check(finished.statusCode == statusOk);
    check(events.front() == "head");
    check(events.back() == "end");
    check(body == expectedBody);
};

} // namespace HttpStreamedResponseTests
