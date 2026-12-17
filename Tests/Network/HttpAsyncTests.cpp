#include "Common.h"

using namespace nano;
using eacp::HTTP::asyncDownload;
using eacp::HTTP::asyncRequest;
using eacp::HTTP::cancelAllAsyncRequests;
using eacp::HTTP::DownloadProgress;
using eacp::HTTP::DownloadRequest;
using eacp::HTTP::Request;
using eacp::HTTP::Response;
using eacp::HTTP::Server;
using eacp::Threads::runEventLoopUntil;
using eacp::Time::MS;

namespace
{
constexpr auto asyncPumpTimeout = MS {5000};

Response respondWith(const std::string& content)
{
    return eacp::HTTP::makePlainTextResponse(200, content);
}

Response stallThenRespond(Gate& gate, const std::string& content)
{
    gate.wait();
    return respondWith(content);
}

bool pumpUntil(const std::function<bool()>& ready)
{
    return runEventLoopUntil(ready, asyncPumpTimeout);
}
} // namespace

auto tDownloadRequestFields = test("HttpAsync/downloadRequestCarriesUrlAndPath") = []
{
    auto req = DownloadRequest("http://example.com/f.bin", "/tmp/f.bin");
    check(req.url == "http://example.com/f.bin");
    check(req.filePath == "/tmp/f.bin");
    check(req.type == "GET");
    check(req.timeout.count == 0);

    auto empty = DownloadRequest();
    check(empty.url.empty());
    check(empty.filePath.empty());
};

auto tDelivers = test("HttpAsync/deliversOnTheMessageThreadExactlyOnce") = []
{
    auto server = Server();

    auto handler = [](const Request&) { return respondWith("hello"); };
    check(server.listen(0, handler));

    auto received = Response();
    auto calls = 0;
    auto onMessageThread = false;

    auto onResponse = [&](const Response& res)
    {
        received = res;
        onMessageThread = eacp::Threads::isMainThread();
        ++calls;
    };

    asyncRequest(Request(urlOf(server, "/ping")), onResponse);

    auto arrived = [&] { return calls > 0; };
    check(pumpUntil(arrived));
    pumpIgnoringStops(MS {50});

    check(calls == 1);
    check(onMessageThread);
    check(received.statusCode == 200);
    check(received.content == "hello");
    check(received.error.empty());

    server.stop();
};

auto tReturnsBeforeTheReply = test("HttpAsync/returnsBeforeTheServerReplies") = []
{
    auto server = Server(threadPoolOptions());
    auto stalled = Gate();

    auto handler = [&](const Request&) { return stallThenRespond(stalled, "slow"); };
    check(server.listen(0, handler));

    auto calls = 0;
    auto onResponse = [&](const Response&) { ++calls; };

    auto beforeTheReply = eacp::Time::Deadline {withoutWaitingForTheServer};
    asyncRequest(Request(urlOf(server, "/slow")), onResponse);

    check(!beforeTheReply.expired());
    check(calls == 0);

    stalled.open();

    auto arrived = [&] { return calls > 0; };
    check(pumpUntil(arrived));

    server.stop();
};

auto tFailureArrives = test("HttpAsync/failureArrivesInTheResponse") = []
{
    auto received = Response();
    auto calls = 0;

    auto onResponse = [&](const Response& res)
    {
        received = res;
        ++calls;
    };

    asyncRequest(Request("http://127.0.0.1:9/nobody-listening"), onResponse);

    auto arrived = [&] { return calls > 0; };
    check(pumpUntil(arrived));

    check(calls == 1);
    check(!received.error.empty());
    check(received.statusCode == 0);
};

auto tHonoursTimeout = test("HttpAsync/honoursTheRequestTimeout") = []
{
    auto server = Server(threadPoolOptions());
    auto stalled = Gate();

    auto handler = [&](const Request&) { return stallThenRespond(stalled, "late"); };
    check(server.listen(0, handler));

    auto req = Request(urlOf(server, "/slow"));
    req.timeout = MS {50};

    auto received = Response();
    auto calls = 0;

    auto onResponse = [&](const Response& res)
    {
        received = res;
        ++calls;
    };

    auto beforeTheServerReplies = eacp::Time::Deadline {withoutWaitingForTheServer};
    asyncRequest(req, onResponse);

    auto arrived = [&] { return calls > 0; };
    check(pumpUntil(arrived));

    check(!beforeTheServerReplies.expired());
    check(!received.error.empty());

    stalled.open();
    server.stop();
};

auto tCancelAllStops = test("HttpAsync/cancelAllStopsTheCallback") = []
{
    auto server = Server(threadPoolOptions());
    auto stalled = Gate();

    auto handler = [&](const Request&) { return stallThenRespond(stalled, "late"); };
    check(server.listen(0, handler));

    auto calls = 0;
    auto onResponse = [&](const Response&) { ++calls; };

    asyncRequest(Request(urlOf(server, "/slow")), onResponse);
    cancelAllAsyncRequests();

    // Let the reply the cancel raced actually land, behind a request sent after
    // it: the callback still must not fire.
    stalled.open();

    auto barrierCalls = 0;
    auto onBarrier = [&](const Response&) { ++barrierCalls; };
    asyncRequest(Request(urlOf(server, "/after")), onBarrier);
    check(pumpUntil([&] { return barrierCalls > 0; }));

    check(calls == 0);

    server.stop();
};

auto tDownloadWritesTheFile = test("HttpAsync/downloadWritesTheFile") = []
{
    auto server = Server();

    auto handler = [](const Request&) { return respondWith("payload-bytes"); };
    check(server.listen(0, handler));

    const auto temporary = eacp::TemporaryFile {"-async-download"};
    const auto destination = temporary.path().str();
    auto req = DownloadRequest(urlOf(server, "/file"), destination);

    auto received = Response();
    auto calls = 0;

    auto onResponse = [&](const Response& res)
    {
        received = res;
        ++calls;
    };

    asyncDownload(req, onResponse);

    auto arrived = [&] { return calls > 0; };
    check(pumpUntil(arrived));

    check(calls == 1);
    check(received.error.empty());
    check(received.statusCode == 200);
    check(readFile(destination) == "payload-bytes");

    server.stop();
};

auto tDownloadFillsTheCallersProgress =
    test("HttpAsync/downloadFillsTheCallersProgress") = []
{
    auto server = Server();
    auto body = std::string(64 * 1024, 'p');

    auto handler = [&](const Request&) { return respondWith(body); };
    check(server.listen(0, handler));

    const auto temporary = eacp::TemporaryFile {"-async-download-progress"};
    auto progress = DownloadProgress();
    auto req = DownloadRequest(urlOf(server, "/file"), temporary.path().str());
    req.progress = &progress;

    auto received = Response();
    auto calls = 0;

    auto onResponse = [&](const Response& res)
    {
        received = res;
        ++calls;
    };

    asyncDownload(req, onResponse);

    auto arrived = [&] { return calls > 0; };
    check(pumpUntil(arrived));

    check(received.statusCode == 200);
    check(progress.bytesReceived.load() == (std::int64_t) body.size());
    check(progress.totalBytes.load() == (std::int64_t) body.size());
    check(progress.done.load());

    server.stop();
};

auto tDownloadHonoursTheCallersCancel =
    test("HttpAsync/downloadHonoursTheCallersCancel") = []
{
    auto server = Server(threadPoolOptions());
    auto stalled = Gate();

    auto handler = [&](const Request&) { return stallThenRespond(stalled, "late"); };
    check(server.listen(0, handler));

    const auto temporary = eacp::TemporaryFile {"-async-download-cancel"};
    auto progress = DownloadProgress();
    auto req = DownloadRequest(urlOf(server, "/slow"), temporary.path().str());
    req.progress = &progress;

    auto received = Response();
    auto calls = 0;

    auto onResponse = [&](const Response& res)
    {
        received = res;
        ++calls;
    };

    asyncDownload(req, onResponse);
    progress.cancel.store(true);

    auto arrived = [&] { return calls > 0; };
    check(pumpUntil(arrived));
    check(!received.error.empty());

    // Should the cancel not have reached the transfer, keep its late reply
    // from calling into this finished test.
    cancelAllAsyncRequests();
    stalled.open();
    server.stop();
};

auto tDownloadWithoutPath = test("HttpAsync/downloadWithoutAPathFails") = []
{
    auto req = DownloadRequest();
    req.url = "http://127.0.0.1:9/nobody-listening";

    auto received = Response();
    auto calls = 0;

    auto onResponse = [&](const Response& res)
    {
        received = res;
        ++calls;
    };

    asyncDownload(req, onResponse);

    auto arrived = [&] { return calls > 0; };
    check(pumpUntil(arrived));

    check(calls == 1);
    check(received.error == "No destination file path");
};
