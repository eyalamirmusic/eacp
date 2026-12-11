#include "Common.h"

#include <eacp/Core/Utils/FileWriter.h>

#if defined(_WIN32)
#include <eacp/Core/Utils/WinInclude.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

using namespace nano;

namespace HttpStreamingBodyTests
{
using eacp::HTTP::Request;
using eacp::HTTP::RequestBodyReader;
using eacp::HTTP::Response;
using eacp::HTTP::Server;

constexpr auto mebibyte = std::int64_t {1024 * 1024};
constexpr auto largeBodyBytes = 160 * mebibyte;

// Measured after a small warm-up upload: the first upload in a process costs
// about 60 MiB on macOS whatever its size, NSURLSession's own, which left a
// loaded runner a few MiB short of a bound taken before it. Warmed, a 160 MiB
// body costs 5-13 MiB; one held whole would cost all 160.
constexpr auto largestAllowedPeakGrowth = 32 * mebibyte;
constexpr auto handlerReadSize = std::size_t {64 * 1024};
constexpr auto exchangeTimeout = eacp::Time::MS {60000};
constexpr auto statusOk = 200;
constexpr auto statusBadRequest = 400;
constexpr auto statusPayloadTooLarge = 413;
constexpr auto largestAcceptedBody = std::int64_t {1024};

#if defined(__APPLE__)
constexpr auto maxResidentSetUnitBytes = std::int64_t {1};
#else
constexpr auto maxResidentSetUnitBytes = std::int64_t {1024};
#endif

// The process's peak resident memory so far, which only ever grows: reading it
// before and after a transfer bounds what the transfer itself held at once.
std::int64_t getPeakResidentBytes()
{
#if defined(_WIN32)
    auto counters = PROCESS_MEMORY_COUNTERS {};
    K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
    return (std::int64_t) counters.PeakWorkingSetSize;
#else
    auto usage = rusage {};
    getrusage(RUSAGE_SELF, &usage);
    return (std::int64_t) usage.ru_maxrss * maxResidentSetUnitBytes;
#endif
}

constexpr auto patternPeriod = std::int64_t {251};

// The pattern from offset 0, one period longer than any slice taken from it,
// so the bytes at any offset are a slice starting at offset % patternPeriod:
// byte by byte, writing and checking 160 MiB was seconds of a debug build's
// CPU, which a loaded machine stretches.
const std::string& getPatternRun()
{
    static const auto run = []
    {
        auto bytes = std::string((std::size_t) (mebibyte + patternPeriod), '\0');

        for (auto i = std::size_t {0}; i < bytes.size(); ++i)
            bytes[i] = (char) ((std::int64_t) i % patternPeriod);

        return bytes;
    }();

    return run;
}

std::string_view getPatternAt(std::int64_t offset, std::size_t length)
{
    return std::string_view(getPatternRun())
        .substr((std::size_t) (offset % patternPeriod), length);
}

void writePatternFile(const std::string& path, std::int64_t size)
{
    auto writer = eacp::FileWriter(eacp::FilePath(path));

    for (auto written = std::int64_t {0}; written < size; written += mebibyte)
        writer.write(getPatternAt(written, (std::size_t) mebibyte));
}

struct BodyTally
{
    std::int64_t byteCount = 0;
    std::size_t largestPiece = 0;
    bool matchesPattern = true;
    std::optional<std::int64_t> declaredLength;
};

void tallyWholeBody(RequestBodyReader& body, BodyTally& tally)
{
    tally.declaredLength = body.getDeclaredLength();

    while (true)
    {
        auto piece = body.readSome(handlerReadSize);

        if (piece.empty())
            return;

        if (piece != getPatternAt(tally.byteCount, piece.size()))
            tally.matchesPattern = false;

        tally.byteCount += (std::int64_t) piece.size();
        tally.largestPiece = std::max(tally.largestPiece, piece.size());
    }
}

Response makeTextResponse(int statusCode, const std::string& text)
{
    auto response = Response();
    response.statusCode = statusCode;
    response.setContent(text, "text/plain");
    return response;
}

// The server reads headers on the event loop on Apple, so the client has to
// run off it while it spins. Each case checks what the exchange produced, so
// a loop that stops spinning first is no failure of its own: the 160 MiB
// upload takes a debug build 25 s on an idle Windows box and three to seven
// times that on a loaded one, while the rest of it runs off the loop anyway.
void runClientWhileServing(Server& server, const std::function<void()>& client)
{
    runOffTheLoop(client, exchangeTimeout);
    server.stop();
}

std::string receiveUntilClosed(eacp::TCP::Connection& connection)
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

std::string exchangeRawBytes(Server& server, const std::string& requestBytes)
{
    auto reply = std::string();

    runClientWhileServing(server,
                          [&]
                          {
                              auto connection = eacp::TCP::Connection::connect(
                                  {"127.0.0.1", (std::uint16_t) server.boundPort()});
                              connection.send(requestBytes);
                              reply = receiveUntilClosed(connection);
                          });

    return reply;
}

std::string echoWholeBody(RequestBodyReader& body)
{
    auto whole = std::string();

    while (true)
    {
        auto piece = body.readSome(handlerReadSize);

        if (piece.empty())
            return whole;

        whole.append(piece);
    }
}

auto tLargeBodyStreamsFlat =
    test("HttpStreamingBody/largeBodyStreamsWithFlatMemory") = []
{
    const auto bodyFile = eacp::TemporaryFile {"-streaming-large-body.bin"};
    const auto bodyPath = bodyFile.path().str();
    writePatternFile(bodyPath, largeBodyBytes);

    auto tally = BodyTally();
    auto server = Server();
    server.addStreamingRoute("PUT",
                             "/upload",
                             [&](const Request&, RequestBodyReader& body)
                             {
                                 tallyWholeBody(body, tally);
                                 return makeTextResponse(statusOk, "stored");
                             });
    check(server.listen(0));

    const auto warmUpFile = eacp::TemporaryFile {"-streaming-warm-up-body.bin"};
    const auto warmUpPath = warmUpFile.path().str();
    writePatternFile(warmUpPath, mebibyte);

    auto upload = [&](const std::string& path)
    {
        auto request = Request(baseUrl(server.boundPort()) + "/upload");
        request.type = "PUT";
        request.bodyFilePath = path;
        return request.perform();
    };

    auto warmUp = Response();
    auto response = Response();
    auto peakGrowth = std::int64_t {0};

    runClientWhileServing(server,
                          [&]
                          {
                              warmUp = upload(warmUpPath);
                              tally = BodyTally();

                              auto peakBefore = getPeakResidentBytes();
                              response = upload(bodyPath);
                              peakGrowth = getPeakResidentBytes() - peakBefore;
                          });

    check(warmUp.statusCode == statusOk);
    check(response.statusCode == statusOk);
    check(tally.byteCount == largeBodyBytes);
    check(tally.declaredLength == largeBodyBytes);
    check(tally.matchesPattern);
    check(tally.largestPiece <= handlerReadSize);
    check(peakGrowth < largestAllowedPeakGrowth);
};

auto tChunkedBody = test("HttpStreamingBody/chunkedBodyIsDecoded") = []
{
    auto received = std::string();
    auto declaredLength = std::optional<std::int64_t>(0);
    auto server = Server();
    server.addStreamingRoute("PUT",
                             "/upload",
                             [&](const Request&, RequestBodyReader& body)
                             {
                                 declaredLength = body.getDeclaredLength();
                                 received = echoWholeBody(body);
                                 return makeTextResponse(statusOk, "ok");
                             });
    check(server.listen(0));

    auto reply = exchangeRawBytes(server,
                                  "PUT /upload HTTP/1.1\r\n"
                                  "Transfer-Encoding: chunked\r\n\r\n"
                                  "5;name=value\r\nhello\r\n"
                                  "6\r\n world\r\n"
                                  "0\r\nTrailer: x\r\n\r\n");

    check(reply.starts_with("HTTP/1.1 200"));
    check(received == "hello world");
    check(!declaredLength.has_value());
};

auto tMalformedChunk = test("HttpStreamingBody/malformedChunkIsRejected") = []
{
    auto server = Server();
    server.addStreamingRoute("PUT",
                             "/upload",
                             [](const Request&, RequestBodyReader& body)
                             {
                                 echoWholeBody(body);
                                 return makeTextResponse(statusOk, "ok");
                             });
    check(server.listen(0));

    auto reply = exchangeRawBytes(server,
                                  "PUT /upload HTTP/1.1\r\n"
                                  "Transfer-Encoding: chunked\r\n\r\n"
                                  "zz\r\nhello\r\n0\r\n\r\n");

    check(reply.starts_with("HTTP/1.1 400"));
};

auto tInvalidContentLength =
    test("HttpStreamingBody/invalidContentLengthIsRejected") = []
{
    auto handlerCalled = false;
    auto server = Server();
    server.addStreamingRoute("PUT",
                             "/upload",
                             [&](const Request&, RequestBodyReader&)
                             {
                                 handlerCalled = true;
                                 return makeTextResponse(statusOk, "ok");
                             });
    check(server.listen(0));

    auto reply = exchangeRawBytes(
        server, "PUT /upload HTTP/1.1\r\nContent-Length: twelve\r\n\r\n");

    check(reply.starts_with("HTTP/1.1 400"));
    check(!handlerCalled);
};

// The client declares a body it never sends and waits for 100 Continue, so
// only a reply that reads nothing can reach it.
auto tRejectsEarly = test("HttpStreamingBody/rejectsBeforeReadingTheBody") = []
{
    auto server = Server();
    server.addStreamingRoute("PUT",
                             "/upload",
                             [](const Request&, RequestBodyReader& body)
                             {
                                 if (body.getDeclaredLength() > largestAcceptedBody)
                                     return makeTextResponse(statusPayloadTooLarge,
                                                             "too large");

                                 return makeTextResponse(statusOk, "ok");
                             });
    check(server.listen(0));

    auto reply = exchangeRawBytes(server,
                                  "PUT /upload HTTP/1.1\r\n"
                                  "Content-Length: 10000000000\r\n"
                                  "Expect: 100-continue\r\n\r\n");

    check(reply.starts_with("HTTP/1.1 413"));
    check(!eacp::Strings::contains(reply, "100 Continue"));
};

auto tExpectContinue = test("HttpStreamingBody/sendsContinueOnFirstRead") = []
{
    auto received = std::string();
    auto server = Server();
    server.addStreamingRoute("PUT",
                             "/upload",
                             [&](const Request&, RequestBodyReader& body)
                             {
                                 received = echoWholeBody(body);
                                 return makeTextResponse(statusOk, "ok");
                             });
    check(server.listen(0));

    auto interim = std::string();
    auto reply = std::string();

    runClientWhileServing(server,
                          [&]
                          {
                              auto connection = eacp::TCP::Connection::connect(
                                  {"127.0.0.1", (std::uint16_t) server.boundPort()});
                              connection.send("PUT /upload HTTP/1.1\r\n"
                                              "Content-Length: 5\r\n"
                                              "Expect: 100-continue\r\n\r\n");
                              interim = connection.receiveLine();
                              connection.receiveLine();
                              connection.send("hello");
                              reply = receiveUntilClosed(connection);
                          });

    check(interim == "HTTP/1.1 100 Continue");
    check(reply.starts_with("HTTP/1.1 200"));
    check(received == "hello");
};

auto tWildcardRoutes =
    test("HttpStreamingBody/wildcardRoutesMatchUnderTheirPrefix") = []
{
    auto server = Server();
    server.get("/objects/*",
               [](const Request& request)
               {
                   return makeTextResponse(statusOk,
                                           "under " + request.pathWithoutQuery());
               });
    server.get("/objects/a/*",
               [](const Request&) { return makeTextResponse(statusOk, "longer"); });
    server.get("/objects/exact",
               [](const Request&) { return makeTextResponse(statusOk, "exact"); });
    check(server.listen(0));

    auto base = baseUrl(server.boundPort());
    auto nested = Response();
    auto longer = Response();
    auto exact = Response();
    auto bare = Response();

    runClientWhileServing(server,
                          [&]
                          {
                              nested =
                                  Request(base + "/objects/b/parts/1").perform();
                              longer = Request(base + "/objects/a/parts").perform();
                              exact = Request(base + "/objects/exact").perform();
                              bare = Request(base + "/objects").perform();
                          });

    check(nested.content == "under /objects/b/parts/1");
    check(longer.content == "longer");
    check(exact.content == "exact");
    check(bare.statusCode == 404);
};

auto tBufferedRoutesBeside =
    test("HttpStreamingBody/bufferedRoutesStillReadWholeBodies") = []
{
    auto server = Server();
    server.post("/echo",
                [](const Request& request)
                { return makeTextResponse(statusOk, request.body); });
    server.addStreamingRoute(
        "PUT",
        "/echo",
        [](const Request&, RequestBodyReader& body)
        { return makeTextResponse(statusOk, echoWholeBody(body)); });
    check(server.listen(0));

    auto base = baseUrl(server.boundPort());
    auto buffered = Response();
    auto streamed = Response();

    runClientWhileServing(server,
                          [&]
                          {
                              buffered =
                                  Request::post(base + "/echo", "whole").perform();

                              auto put = Request::post(base + "/echo", "pieces");
                              put.type = "PUT";
                              streamed = put.perform();
                          });

    check(buffered.content == "whole");
    check(streamed.content == "pieces");
};

auto tFileResponse = test("HttpStreamingBody/responseBodyIsSentFromAFile") = []
{
    const auto responseFile = eacp::TemporaryFile {"-streaming-response.bin"};
    const auto filePath = responseFile.path().str();
    writePatternFile(filePath, mebibyte);

    auto server = Server();
    server.get("/file",
               [&](const Request&)
               {
                   auto response = Response();
                   response.statusCode = statusOk;
                   response.contentFilePath = filePath;
                   return response;
               });
    check(server.listen(0));

    auto response = Response();
    runClientWhileServing(
        server,
        [&]
        { response = Request(baseUrl(server.boundPort()) + "/file").perform(); });

    check(response.statusCode == statusOk);
    check(response.content == readFile(filePath));
};

} // namespace HttpStreamingBodyTests
