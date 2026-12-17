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
using eacp::HTTP::streamsResponseBodies;
using Clock = std::chrono::steady_clock;

constexpr auto pieceCount = 4;
constexpr auto pauseBetweenPieces = std::chrono::milliseconds {150};
// NSURLSession drops a response whose error arrives in the same read as its head.
constexpr auto pauseBeforeCuttingShort = pauseBetweenPieces;
constexpr auto statusOk = 200;
constexpr auto statusNoContent = 204;
constexpr auto statusBadGateway = 502;
constexpr auto eventStreamType = "text/event-stream";
constexpr auto asyncPumpTimeout = eacp::Time::MS {5000};
constexpr auto sizeLimit = 2500;
constexpr auto limitedPieceSize = 1000;
constexpr auto pauseBetweenLimitedPieces = std::chrono::milliseconds {50};
constexpr auto writeSize = 64 * 1024;
constexpr auto largeBodySize = 96 * writeSize;
constexpr auto endlessBodySize = std::int64_t {512} * 1024 * 1024;
constexpr auto shortestLoopSlice = eacp::Time::MS {1};
constexpr auto mostWrittenWhileHeldBack = std::int64_t {32 * 1024 * 1024};
constexpr auto holdTheLoopFor = std::chrono::milliseconds {500};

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

void writeAllEvents(ResponseBodyWriter& reply)
{
    reply.begin(getEventStreamHead());

    for (auto index = 0; index < pieceCount; ++index)
        reply.write(getEvent(index));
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
    auto stream = [&] { response = performStreaming(request, callbacks); };
    check(runOffTheLoop(stream));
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

    auto relayPiece = [&reply](std::string_view piece) { reply.write(piece); };

    auto callbacks = ResponseStreamCallbacks();
    callbacks.onHead = relayHead;
    callbacks.onBodyPiece = relayPiece;

    auto upstream =
        performStreaming(Request::post(upstreamUrl, request.body), callbacks);

    if (!upstream.error.empty())
        eacp::HTTP::throwError(upstream.error, statusBadGateway);
}

std::string receiveStreamedReplyUntilClosed(eacp::TCP::Connection& connection)
{
    auto received = std::string();

    while (true)
    {
        auto more = std::string();

        try
        {
            more = connection.receive();
        }
        catch (const eacp::TCP::Error&)
        {
            return received;
        }

        if (more.empty())
            return received;

        received.append(more);
    }
}

std::string exchangeStreamedRawBytes(Server& server, const std::string& requestBytes)
{
    auto reply = std::string();

    auto exchange = [&]
    {
        auto connection = eacp::TCP::Connection::connect(
            {"127.0.0.1", (std::uint16_t) server.boundPort()});
        connection.send(requestBytes);
        reply = receiveStreamedReplyUntilClosed(connection);
    };

    check(runOffTheLoop(exchange));
    server.stop();
    return reply;
}

std::string getBodyAfterHeaders(const std::string& reply)
{
    auto headersEnd = reply.find("\r\n\r\n");

    if (headersEnd == std::string::npos)
        return {};

    return reply.substr(headersEnd + 4);
}

bool isChunked(const std::string& reply)
{
    return eacp::Strings::toLower(reply).find("transfer-encoding: chunked")
           != std::string::npos;
}

auto tFirstPieceEarly =
    test("HttpStreamedResponse/firstPieceArrivesBeforeTheLastIsWritten") = []
{
    auto written = WrittenPieces();
    auto writeEvents = [&](const Request&, ResponseBodyWriter& reply)
    { writeEventsWithPauses(reply, written); };

    auto server = Server();
    server.addStreamingResponseRoute("GET", "/events", writeEvents);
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

    if (streamsResponseBodies())
    {
        check(received.pieces.size() >= 2);
        check(received.arrivals.front() < written.lastPieceWrittenAt);
    }
};

auto tProxyRelays =
    test("HttpStreamedResponse/proxyRelaysEventStreamPiecesAsTheyArrive") = []
{
    auto written = WrittenPieces();
    auto writeEvents = [&](const Request&, ResponseBodyWriter& reply)
    { writeEventsWithPauses(reply, written); };

    auto upstream = Server();
    upstream.addStreamingResponseRoute("POST", "/events", writeEvents);
    check(upstream.listen(0));

    auto upstreamUrl = urlOf(upstream, "/events");
    auto relay = [&](const Request& request, ResponseBodyWriter& reply)
    { relayUpstream(upstreamUrl, request, reply); };

    auto proxy = Server();
    proxy.addStreamingResponseRoute("POST", "/relay", relay);
    check(proxy.listen(0));

    auto received = ReceivedPieces();
    auto response = streamOffTheLoop(
        proxy, Request::post(urlOf(proxy, "/relay"), "{}"), received);
    upstream.stop();

    check(response.error.empty());
    check(response.statusCode == statusOk);
    check(getHeader(received.head, "Content-Type") == eventStreamType);
    check(received.getBody() == getAllEvents(pieceCount));

    if (streamsResponseBodies())
    {
        check(received.pieces.size() >= 2);
        check(received.arrivals.front() < written.lastPieceWrittenAt);
    }
};

// Where the body arrives whole there is no middle of the stream to cancel in.
auto tCancelMidStream = test("HttpStreamedResponse/cancellingMidStreamEndsIt") = []
{
    if (!streamsResponseBodies())
        return;

    auto clientHasCancelled = Gate();
    auto laterWriteReachedClient = true;

    auto writeUntilCancelled = [&](const Request&, ResponseBodyWriter& reply)
    {
        reply.begin(getEventStreamHead());
        reply.write(getEvent(0));
        clientHasCancelled.wait();
        laterWriteReachedClient = reply.write(getEvent(1));

        for (auto index = 2; index < pieceCount && laterWriteReachedClient; ++index)
        {
            std::this_thread::sleep_for(pauseBetweenPieces);
            laterWriteReachedClient = reply.write(getEvent(index));
        }
    };

    auto server = Server();
    server.addStreamingResponseRoute("GET", "/events", writeUntilCancelled);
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

    auto streamThenCancel = [&]
    {
        auto started = Clock::now();
        response = performStreaming(request, callbacks);
        requestTime = std::chrono::duration_cast<std::chrono::milliseconds>(
            Clock::now() - started);
        clientHasCancelled.open();
    };

    check(runOffTheLoop(streamThenCancel));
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
    auto writeThenFail = [](const Request&, ResponseBodyWriter& reply)
    {
        reply.begin(getEventStreamHead());
        reply.write(getEvent(0));
        std::this_thread::sleep_for(pauseBeforeCuttingShort);
        throw std::runtime_error("The upstream stopped part-way");
    };

    auto upstream = Server();
    upstream.addStreamingResponseRoute("POST", "/events", writeThenFail);
    check(upstream.listen(0));

    auto upstreamUrl = urlOf(upstream, "/events");
    auto relay = [&](const Request& request, ResponseBodyWriter& reply)
    { relayUpstream(upstreamUrl, request, reply); };

    auto proxy = Server();
    proxy.addStreamingResponseRoute("POST", "/relay", relay);
    check(proxy.listen(0));

    auto received = ReceivedPieces();
    auto response = streamOffTheLoop(
        proxy, Request::post(urlOf(proxy, "/relay"), "{}"), received);
    upstream.stop();

    if (!streamsResponseBodies())
    {
        check(response.statusCode == statusBadGateway);
        return;
    }

    check(!response.error.empty());
    check(received.head.statusCode == statusOk);
    check(received.getBody() == getEvent(0));
};

auto tErrorBeforeWriting =
    test("HttpStreamedResponse/errorBeforeWritingIsAWholeResponse") = []
{
    auto failBeforeWriting = [](const Request&, ResponseBodyWriter&)
    { eacp::HTTP::throwError("Not today", statusBadGateway); };

    auto server = Server();
    server.addStreamingResponseRoute("POST", "/events", failBeforeWriting);
    check(server.listen(0));

    auto received = ReceivedPieces();
    auto response = streamOffTheLoop(
        server, Request::post(urlOf(server, "/events"), "{}"), received);

    check(response.error.empty());
    check(response.statusCode == statusBadGateway);
    check(received.getBody() == "Not today");
};

auto tHttp11Chunked =
    test("HttpStreamedResponse/anHttp11ClientGetsAChunkedBody") = []
{
    auto writeEvents = [](const Request&, ResponseBodyWriter& reply)
    { writeAllEvents(reply); };

    auto server = Server();
    server.addStreamingResponseRoute("GET", "/events", writeEvents);
    check(server.listen(0));

    auto reply = exchangeStreamedRawBytes(
        server, "GET /events HTTP/1.1\r\nHost: localhost\r\n\r\n");

    check(reply.starts_with("HTTP/1.1 200"));
    check(isChunked(reply));
    check(reply.ends_with("0\r\n\r\n"));
};

auto tHttp10UntilClose =
    test("HttpStreamedResponse/anHttp10ClientGetsABodyEndedByTheClose") = []
{
    auto writeEvents = [](const Request&, ResponseBodyWriter& reply)
    { writeAllEvents(reply); };

    auto server = Server();
    server.addStreamingResponseRoute("GET", "/events", writeEvents);
    check(server.listen(0));

    auto reply = exchangeStreamedRawBytes(server, "GET /events HTTP/1.0\r\n\r\n");

    check(reply.starts_with("HTTP/1.1 200"));
    check(!isChunked(reply));
    check(getBodyAfterHeaders(reply) == getAllEvents(pieceCount));
};

auto tHeadRequest = test("HttpStreamedResponse/aHeadRequestGetsTheHeadersAlone") = []
{
    auto writeEvents = [](const Request&, ResponseBodyWriter& reply)
    { writeAllEvents(reply); };

    auto server = Server();
    server.addStreamingResponseRoute("HEAD", "/events", writeEvents);
    check(server.listen(0));

    auto reply = exchangeStreamedRawBytes(
        server, "HEAD /events HTTP/1.1\r\nHost: localhost\r\n\r\n");

    check(reply.starts_with("HTTP/1.1 200"));
    check(reply.find(eventStreamType) != std::string::npos);
    check(!isChunked(reply));
    check(reply.ends_with("\r\n\r\n"));
    check(getBodyAfterHeaders(reply).empty());
};

void replyWithNoContent(const Request&, ResponseBodyWriter& reply)
{
    reply.begin({.statusCode = statusNoContent, .headers = {}});
    reply.write("dropped");
}

auto tNoContentFraming =
    test("HttpStreamedResponse/aNoContentStatusSendsTheHeadersAlone") = []
{
    auto server = Server();
    server.addStreamingResponseRoute("GET", "/empty", replyWithNoContent);
    check(server.listen(0));

    auto reply = exchangeStreamedRawBytes(
        server, "GET /empty HTTP/1.1\r\nHost: localhost\r\n\r\n");

    check(reply.starts_with("HTTP/1.1 204"));
    check(!isChunked(reply));
    check(getBodyAfterHeaders(reply).empty());
};

auto tNoContentClient =
    test("HttpStreamedResponse/aNoContentStatusReachesTheClientWithoutABody") = []
{
    auto server = Server();
    server.addStreamingResponseRoute("GET", "/empty", replyWithNoContent);
    check(server.listen(0));

    auto received = ReceivedPieces();
    auto response =
        streamOffTheLoop(server, Request(urlOf(server, "/empty")), received);

    check(response.error.empty());
    check(response.statusCode == statusNoContent);
    check(received.head.statusCode == statusNoContent);
    check(received.getBody().empty());
};

auto tDeclaredTooLarge =
    test("HttpStreamedResponse/aDeclaredBodyOverTheLimitFailsBeforeTheHead") = []
{
    auto replyWhole = [](const Request&)
    {
        auto response = Response();
        response.statusCode = statusOk;
        response.content = pattern(0, sizeLimit * 4);
        return response;
    };

    auto server = Server();
    server.get("/whole", replyWhole);
    check(server.listen(0));

    auto request = Request(urlOf(server, "/whole"));
    request.maxResponseSize = sizeLimit;

    auto received = ReceivedPieces();
    auto response = streamOffTheLoop(server, request, received);

    check(response.error == eacp::HTTP::responseTooLargeError(sizeLimit));
    check(!received.hasHead);
    check(received.pieces.empty());
};

auto tUndeclaredTooLarge =
    test("HttpStreamedResponse/anUndeclaredBodyOverTheLimitFailsAsItGrows") = []
{
    auto writePieces = [](const Request&, ResponseBodyWriter& reply)
    {
        reply.begin(getEventStreamHead());

        for (auto index = 0; index < pieceCount; ++index)
        {
            if (!reply.write(pattern(index * limitedPieceSize, limitedPieceSize)))
                return;

            std::this_thread::sleep_for(pauseBetweenLimitedPieces);
        }
    };

    auto server = Server();
    server.addStreamingResponseRoute("GET", "/events", writePieces);
    check(server.listen(0));

    auto request = Request(urlOf(server, "/events"));
    request.maxResponseSize = sizeLimit;

    auto received = ReceivedPieces();
    auto response = streamOffTheLoop(server, request, received);

    check(response.error == eacp::HTTP::responseTooLargeError(sizeLimit));
    check((int) received.getBody().size() <= sizeLimit);

    if (streamsResponseBodies())
        check(received.hasHead);
};

auto tAsyncOrder = test(
    "HttpStreamedResponse/asyncDeliversHeadPiecesThenTheEndOnTheMessageThread") = []
{
    auto echoEvents = [](const Request& request, ResponseBodyWriter& reply)
    {
        reply.begin(getEventStreamHead());

        for (auto index = 0; index < pieceCount; ++index)
            reply.write(request.body + getEvent(index));
    };

    auto server = Server();
    server.addStreamingResponseRoute("POST", "/events", echoEvents);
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

    auto isFinished = [&] { return hasFinished; };

    asyncStreamingRequest(
        Request::post(urlOf(server, "/events"), "echo "), callbacks, onFinished);
    check(eacp::Threads::runEventLoopUntil(isFinished, asyncPumpTimeout));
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

auto tAsyncLargeBody =
    test("HttpStreamedResponse/asyncDeliversABodyLargerThanItHoldsBack") = []
{
    auto writeLargeBody = [](const Request&, ResponseBodyWriter& reply)
    {
        reply.begin(getEventStreamHead());
        auto offset = 0;

        while (offset < largeBodySize && reply.write(pattern(offset, writeSize)))
            offset += writeSize;
    };

    auto server = Server();
    server.addStreamingResponseRoute("GET", "/large", writeLargeBody);
    check(server.listen(0));

    auto body = std::string();
    auto hasFinished = false;
    auto finished = Response();

    auto callbacks = ResponseStreamCallbacks();
    callbacks.onBodyPiece = [&](std::string_view piece) { body.append(piece); };

    auto onFinished = [&](const Response& response)
    {
        finished = response;
        hasFinished = true;
    };

    auto isFinished = [&] { return hasFinished; };

    asyncStreamingRequest(Request(urlOf(server, "/large")), callbacks, onFinished);
    check(eacp::Threads::runEventLoopUntil(isFinished, fetchTimeout));
    server.stop();

    check(finished.error.empty());
    check(body == pattern(0, largeBodySize));
};

// The message thread takes nothing while it sleeps, so the worker stops
// reading once it holds its bound, and the server's writes back up behind it.
// Where the body arrives whole there is no head until it has all been read.
auto tCancelHeldBack =
    test("HttpStreamedResponse/cancellingAStreamTheLoopHasNotTakenEndsIt") = []
{
    if (!streamsResponseBodies())
        return;

    auto written = std::atomic<std::int64_t> {0};
    auto serverHasFinished = std::atomic<bool> {false};

    auto writeUntilTheClientGoes = [&](const Request&, ResponseBodyWriter& reply)
    {
        reply.begin(getEventStreamHead());
        auto piece = pattern(0, writeSize);

        while (written.load() < endlessBodySize && reply.write(piece))
            written += writeSize;

        serverHasFinished = true;
    };

    auto server = Server();
    server.addStreamingResponseRoute("GET", "/endless", writeUntilTheClientGoes);
    check(server.listen(0));

    auto hasHead = false;
    auto hasCancelled = false;
    auto callbacksAfterCancel = 0;
    auto hasFinished = false;

    auto callbacks = ResponseStreamCallbacks();
    callbacks.onHead = [&](const ResponseHead&) { hasHead = true; };
    callbacks.onBodyPiece = [&](std::string_view)
    {
        if (hasCancelled)
            ++callbacksAfterCancel;
    };

    auto onFinished = [&](const Response&) { hasFinished = true; };
    auto isStreaming = [&] { return hasHead; };
    auto isServerDone = [&] { return serverHasFinished.load(); };

    asyncStreamingRequest(Request(urlOf(server, "/endless")), callbacks, onFinished);
    check(eacp::Threads::runEventLoopUntil(
        isStreaming, fetchTimeout, shortestLoopSlice));

    auto writtenBeforeHoldingTheLoop = written.load();
    std::this_thread::sleep_for(holdTheLoopFor);
    auto writtenWhileHeldBack = written.load() - writtenBeforeHoldingTheLoop;
    auto serverFinishedWhileHeldBack = serverHasFinished.load();

    eacp::HTTP::cancelAllAsyncRequests();
    hasCancelled = true;

    check(
        eacp::Threads::runEventLoopUntil(isServerDone, withoutWaitingForTheServer));
    pumpIgnoringStops(eacp::Time::MS {100});
    server.stop();

    check(!serverFinishedWhileHeldBack);
    check(writtenWhileHeldBack < mostWrittenWhileHeldBack);
    check(callbacksAfterCancel == 0);
    check(!hasFinished);
};

} // namespace HttpStreamedResponseTests
