#include "Common.h"
#include <eacp/Network/HTTP/HttpProtocol.h>

#include <optional>

using namespace nano;
using eacp::HTTP::DownloadProgress;
using eacp::HTTP::Request;
using eacp::HTTP::Response;
using eacp::HTTP::Server;
using eacp::HTTP::ServerOptions;
using eacp::HTTP::ServerThreadingMode;

namespace
{
struct ParallelRange
{
    std::int64_t first = 0;
    std::int64_t last = 0;
};

std::optional<ParallelRange> parallelRangeOf(std::string_view header)
{
    constexpr auto prefix = std::string_view {"bytes="};

    if (!header.starts_with(prefix))
        return {};

    auto rest = header.substr(prefix.size());
    auto dash = rest.find('-');
    auto first = eacp::HTTP::parseByteCount(rest.substr(0, dash));
    auto last = eacp::HTTP::parseByteCount(rest.substr(dash + 1));

    if (!first || !last)
        return {};

    return ParallelRange {*first, *last};
}

struct RangeStats
{
    std::atomic<int> headCount {0};
    std::atomic<int> rangeCount {0};
    std::atomic<int> fullGetCount {0};
};

Response handleRangeRequest(const Request& req,
                            const std::string& body,
                            RangeStats& stats,
                            bool advertiseRanges)
{
    if (req.type == "HEAD")
    {
        stats.headCount.fetch_add(1);
        auto res = Response();
        res.statusCode = 200;
        res.headers["Content-Length"] = eacp::Strings::toString(body.size());
        if (advertiseRanges)
            res.headers["Accept-Ranges"] = "bytes";
        return res;
    }

    auto rangeHeader = req.getHeader("Range");
    if (rangeHeader.empty() || !advertiseRanges)
    {
        stats.fullGetCount.fetch_add(1);
        auto res = Response();
        res.statusCode = 200;
        res.content = body;
        return res;
    }

    auto range = parallelRangeOf(rangeHeader);

    if (!range)
    {
        auto res = Response();
        res.statusCode = 400;
        return res;
    }

    stats.rangeCount.fetch_add(1);
    return partialContent(body, range->first, range->last);
}

struct ParallelOutcome
{
    Response response;
    bool eventLoopFinished = false;
};

void performParallelDownload(Server& server,
                             const Request& clientRequest,
                             const std::string& destPath,
                             ParallelOutcome& out,
                             eacp::Time::MS timeout = eacp::Time::MS {15000})
{
    auto download = [&] { out.response = clientRequest.downloadTo(destPath); };
    out.eventLoopFinished = runOffTheLoop(download, timeout);
    server.stop();
}

Server makePoolServer()
{
    auto opts = ServerOptions {};
    opts.threading = ServerThreadingMode::ThreadPool;
    opts.threadPoolSize = 8;
    return Server(opts);
}
} // namespace

auto tParallelDownloadReassembles =
    test("HttpParallelDownload/assemblesFileFromRangeWorkers") = []
{
    auto body = pattern(0, 2 * 1024 * 1024 + 137);
    auto stats = RangeStats();

    auto server = makePoolServer();
    check(server.listen(0,
                        [&](const Request& req)
                        { return handleRangeRequest(req, body, stats, true); }));
    auto progress = DownloadProgress();
    auto req = Request(urlOf(server, "/big"));
    req.progress = &progress;
    req.parallelChunks = 4;

    auto out = ParallelOutcome();
    const auto temporary = eacp::TemporaryFile {"-parallel-assembled.bin"};
    const auto destination = temporary.path().str();
    performParallelDownload(server, req, destination, out);

    check(out.eventLoopFinished);
    check(out.response.error.empty());
    check(out.response.statusCode == 200);
    check(stats.headCount.load() == 1);
    check(stats.rangeCount.load() == 4);
    check(stats.fullGetCount.load() == 0);
    check(progress.done.load());
    check(progress.totalBytes.load() == (std::int64_t) body.size());
    check(progress.bytesReceived.load() == (std::int64_t) body.size());
    check(readFile(destination) == body);
};

auto tParallelFallsBackWhenNoRange =
    test("HttpParallelDownload/fallsBackWhenServerLacksAcceptRanges") = []
{
    auto body = pattern(0, 2 * 1024 * 1024 + 9);
    auto stats = RangeStats();

    auto server = makePoolServer();
    check(server.listen(0,
                        [&](const Request& req)
                        { return handleRangeRequest(req, body, stats, false); }));
    auto progress = DownloadProgress();
    auto req = Request(urlOf(server, "/big"));
    req.progress = &progress;
    req.parallelChunks = 4;

    auto out = ParallelOutcome();
    const auto temporary = eacp::TemporaryFile {"-parallel-fallback.bin"};
    const auto destination = temporary.path().str();
    performParallelDownload(server, req, destination, out);

    check(out.eventLoopFinished);
    check(out.response.error.empty());
    check(stats.rangeCount.load() == 0);
    check(stats.fullGetCount.load() == 1);
    check(progress.done.load());
    check(readFile(destination) == body);
};

auto tParallelFallsBackOnSmallFile =
    test("HttpParallelDownload/fallsBackWhenTotalBelowThreshold") = []
{
    auto body = pattern(0, 8 * 1024);
    auto stats = RangeStats();

    auto server = makePoolServer();
    check(server.listen(0,
                        [&](const Request& req)
                        { return handleRangeRequest(req, body, stats, true); }));
    auto req = Request(urlOf(server, "/small"));
    req.parallelChunks = 4;

    auto out = ParallelOutcome();
    const auto temporary = eacp::TemporaryFile {"-parallel-small.bin"};
    const auto destination = temporary.path().str();
    performParallelDownload(server, req, destination, out);

    check(out.eventLoopFinished);
    check(out.response.error.empty());
    check(stats.rangeCount.load() == 0);
    check(stats.fullGetCount.load() == 1);
    check(readFile(destination) == body);
};

auto tParallelReportsIntermediateProgress =
    test("HttpParallelDownload/reportsIntermediateProgress") = []
{
    auto body = pattern(0, 4 * 1024 * 1024 + 31);
    auto stats = RangeStats();
    auto chunkBytes = (std::int64_t) (body.size() / 4);
    auto highestSeen = std::atomic<std::int64_t>(0);

    auto waitUntilObserved = [&](std::int64_t bytes)
    {
        auto deadline = eacp::Time::Deadline {eacp::Time::MS {10000}};
        while (highestSeen.load() < bytes && !deadline.expired())
            eacp::Time::sleepMS(1);
    };

    // Each chunk is held back until the sampler has seen the aggregate
    // include every chunk before it, so the progress climbs in steps the
    // sampler is guaranteed to observe however the threads are scheduled.
    auto steppedHandler = [&](const Request& req)
    {
        auto res = handleRangeRequest(req, body, stats, true);
        if (req.type != "HEAD" && res.statusCode == 206)
        {
            auto start = parallelRangeOf(req.getHeader("Range"))->first;
            auto chunkIndex = start / chunkBytes;
            waitUntilObserved(chunkIndex * chunkBytes);
        }
        return res;
    };

    auto server = makePoolServer();
    check(server.listen(0, steppedHandler));
    auto progress = DownloadProgress();
    auto req = Request(urlOf(server, "/big"));
    req.progress = &progress;
    req.parallelChunks = 4;

    auto samplerStop = std::atomic<bool>(false);
    auto distinctValues = std::atomic<int>(0);
    auto sawIntermediate = std::atomic<bool>(false);
    auto sampler = eacp::Threads::Thread(
        [&]
        {
            auto lastSeen = std::int64_t(-1);
            while (!samplerStop.load())
            {
                auto received = progress.bytesReceived.load();
                auto total = progress.totalBytes.load();
                if (received != lastSeen)
                {
                    lastSeen = received;
                    distinctValues.fetch_add(1);
                }
                if (received > highestSeen.load())
                    highestSeen.store(received);
                if (total > 0 && received > 0 && received < total)
                    sawIntermediate.store(true);
                eacp::Time::sleepMS(1);
            }
        });

    auto out = ParallelOutcome();
    const auto temporary = eacp::TemporaryFile {"-parallel-intermediate.bin"};
    const auto destination = temporary.path().str();
    performParallelDownload(server, req, destination, out);

    samplerStop.store(true);
    sampler.join();

    check(out.eventLoopFinished);
    check(out.response.error.empty());
    check(progress.bytesReceived.load() == (std::int64_t) body.size());
    check(sawIntermediate.load());
    check(distinctValues.load() >= 3);
};

auto tParallelChunksOneSkipsProbe =
    test("HttpParallelDownload/parallelChunksOneIssuesNoHeadProbe") = []
{
    auto body = pattern(0, 2 * 1024 * 1024);
    auto stats = RangeStats();

    auto server = makePoolServer();
    check(server.listen(0,
                        [&](const Request& req)
                        { return handleRangeRequest(req, body, stats, true); }));
    auto req = Request(urlOf(server, "/single"));
    req.parallelChunks = 1;

    auto out = ParallelOutcome();
    const auto temporary = eacp::TemporaryFile {"-parallel-single.bin"};
    const auto destination = temporary.path().str();
    performParallelDownload(server, req, destination, out);

    check(out.eventLoopFinished);
    check(stats.headCount.load() == 0);
    check(stats.rangeCount.load() == 0);
    check(stats.fullGetCount.load() == 1);
    check(readFile(destination) == body);
};
