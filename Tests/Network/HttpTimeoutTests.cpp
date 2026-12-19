#include "Common.h"

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace nano;
using eacp::HTTP::DownloadProgress;
using eacp::HTTP::Request;
using eacp::HTTP::Response;
using eacp::HTTP::Server;
using eacp::Time::MS;

namespace
{
Response okResponse()
{
    return eacp::HTTP::makePlainTextResponse(200, "ok");
}

Response sleepThenRespond(MS duration)
{
    eacp::Time::sleep(duration);
    return okResponse();
}

Response stallThenRespond(Gate& gate)
{
    gate.wait();
    return okResponse();
}

// The bound an idle failure is held to, with room for a loaded runner's
// stalls - and far short of the second a once-a-second idle check would take.
constexpr auto promptlyPastTheIdleLimit = MS {500};
constexpr auto withinALoadedRunnersStalls = MS {5000};

// Every stall a limit has to catch is held open until the client gives up, so
// that limit can be short. A limit a steady transfer has to survive is ten
// gaps long, and the transfer outlasts it.
constexpr auto aLimitThatFires = MS {20};
constexpr auto steadyGap = MS {20};
constexpr auto tenSteadyGaps = MS {200};
constexpr auto piecesOutlastingTenGaps = 12;

// A client that never connects - a test that failed before its request -
// makes accept() give up and the server thread end, rather than hang.
eacp::TCP::Timeouts acceptTimeouts()
{
    auto timeouts = eacp::TCP::Timeouts();
    timeouts.connect = MS {5000};
    return timeouts;
}

// Sends its headers at once and then the body a piece at a time - or, told to
// stall, one piece and then nothing until the test releases it. HTTP::Server
// writes a response in one go, so trickling needs a server of its own.
struct TricklingServer
{
    TricklingServer(int piecesToSend, MS gapToUse, bool stallsToUse)
        : listener(eacp::TCP::Listener::bind(0, acceptTimeouts()))
        , pieces(piecesToSend)
        , gap(gapToUse)
        , stalls(stallsToUse)
    {
        worker.start([this] { serveOnce(); });
    }

    ~TricklingServer()
    {
        stalled.open();
        worker.join();
    }

    void serveOnce()
    {
        try
        {
            auto peer = listener.accept();

            while (!peer.receiveLine().empty())
            {
            }

            peer.send(eacp::Strings::format("HTTP/1.1 200 OK\r\nContent-Length: "
                                            "{}\r\nConnection: close\r\n\r\n",
                                            bodySize()));

            for (auto i = 0; i < pieces; ++i)
            {
                if (stalls && i == 1)
                {
                    reachedTheStall.open();
                    stalled.wait();
                    return;
                }

                if (i > 0)
                    eacp::Time::sleep(gap);

                peer.send(piece());
            }
        }
        catch (const eacp::TCP::Error&)
        {
        }
    }

    static std::string piece() { return std::string(1024, 't'); }

    int bodySize() const { return pieces * (int) piece().size(); }

    std::string url() const { return baseUrl(listener.port()) + "/trickle"; }

    eacp::TCP::Listener listener;
    int pieces;
    MS gap;
    bool stalls;
    Gate reachedTheStall;
    Gate stalled;
    eacp::Threads::Thread worker;
};

Response responseOffTheLoop(const std::function<Response()>& perform)
{
    auto result = Response();
    runOffTheLoop([&] { result = perform(); }, MS {10000});
    return result;
}

struct TimedOutcome
{
    Response response;
    bool gaveUpEarly = false;
};

TimedOutcome performAgainstStall(TricklingServer& server,
                                 const std::function<Response()>& perform)
{
    auto outcome = TimedOutcome();

    auto timed = [&]
    {
        auto beforeTheServerReplies =
            eacp::Time::Deadline {promptlyPastTheIdleLimit};
        auto res = perform();
        outcome.gaveUpEarly = !beforeTheServerReplies.expired();
        server.stalled.open();
        return res;
    };

    outcome.response = responseOffTheLoop(timed);
    return outcome;
}

Response runOnWorkerThread(Server& server, const std::function<Response()>& perform)
{
    auto result = responseOffTheLoop(perform);
    server.stop();
    return result;
}
} // namespace

auto tDefaultIsNoLimit = test("HttpTimeout/defaultsToNoLimit") = []
{
    check(Request().timeout.count == 0);
    check(Request("http://example.com").timeout.count == 0);
    check(Request::post("http://example.com").timeout.count == 0);
};

auto tSlowResponseTimesOut = test("HttpTimeout/slowResponseFailsBeforeTheReply") = []
{
    auto server = Server(threadPoolOptions());
    auto stalled = Gate();

    auto handler = [&](const Request&) { return stallThenRespond(stalled); };
    check(server.listen(0, handler));

    auto req = Request(urlOf(server, "/slow"));
    req.timeout = aLimitThatFires;

    auto gaveUpEarly = false;

    auto perform = [&]
    {
        auto beforeTheServerReplies =
            eacp::Time::Deadline {withoutWaitingForTheServer};
        auto res = eacp::HTTP::httpRequest(req);
        gaveUpEarly = !beforeTheServerReplies.expired();
        stalled.open();
        return res;
    };

    auto res = runOnWorkerThread(server, perform);

    check(gaveUpEarly);
    check(!res.error.empty());
    check(res.statusCode == 0);
    check(res.content.empty());
};

auto tGenerousTimeoutCompletes =
    test("HttpTimeout/generousTimeoutStillCompletes") = []
{
    auto server = Server(threadPoolOptions());

    auto handler = [](const Request&) { return sleepThenRespond(MS {10}); };
    check(server.listen(0, handler));

    auto req = Request(urlOf(server, "/fast"));
    req.timeout = MS {5000};

    auto perform = [&] { return eacp::HTTP::httpRequest(req); };
    auto res = runOnWorkerThread(server, perform);

    check(res.error.empty());
    check(res.statusCode == 200);
    check(res.content == "ok");
};

auto tDownloadTimesOut = test("HttpTimeout/downloadFailsWhenTheServerStalls") = []
{
    auto server = Server(threadPoolOptions());
    auto stalled = Gate();

    auto handler = [&](const Request&) { return stallThenRespond(stalled); };
    check(server.listen(0, handler));

    auto progress = DownloadProgress();

    auto req = Request(urlOf(server, "/slow"));
    req.timeout = aLimitThatFires;
    req.progress = &progress;

    const auto temporary = eacp::TemporaryFile {"-timeout-stalled"};
    const auto destination = temporary.path().str();
    auto gaveUpEarly = false;

    auto perform = [&]
    {
        auto beforeTheServerReplies =
            eacp::Time::Deadline {withoutWaitingForTheServer};
        auto res = req.downloadTo(destination);
        gaveUpEarly = !beforeTheServerReplies.expired();
        stalled.open();
        return res;
    };

    auto res = runOnWorkerThread(server, perform);

    check(gaveUpEarly);
    check(!res.error.empty());
    check(progress.done.load());
};

auto tPhaseLimitsDefaultToUnset = test("HttpTimeout/phaseLimitsDefaultToUnset") = []
{
    auto req = Request();
    check(req.connectTimeout.count == 0);
    check(req.idleTimeout.count == 0);
};

auto tIdleFiresOnStall = test("HttpTimeout/idleTimeoutFiresWhenTheBodyStalls") = []
{
    auto server = TricklingServer(4, MS {0}, true);

    auto req = Request(server.url());
    req.idleTimeout = aLimitThatFires;

    auto outcome = performAgainstStall(server, [&] { return req.perform(); });

    check(outcome.gaveUpEarly);
    check(!outcome.response.error.empty());
    check(outcome.response.statusCode == 0);
};

auto tIdleFiresBeforeHeaders =
    test("HttpTimeout/idleTimeoutFiresWhenNoResponseArrives") = []
{
    auto server = Server(threadPoolOptions());
    auto stalled = Gate();

    auto handler = [&](const Request&) { return stallThenRespond(stalled); };
    check(server.listen(0, handler));

    auto req = Request(urlOf(server, "/silent"));
    req.idleTimeout = aLimitThatFires;

    auto gaveUpEarly = false;

    auto perform = [&]
    {
        auto beforeTheServerReplies =
            eacp::Time::Deadline {promptlyPastTheIdleLimit};
        auto res = req.perform();
        gaveUpEarly = !beforeTheServerReplies.expired();
        stalled.open();
        return res;
    };

    auto res = runOnWorkerThread(server, perform);

    check(gaveUpEarly);
    check(!res.error.empty());
};

auto tIdleSparesSteadyResponse =
    test("HttpTimeout/idleTimeoutSparesASlowButSteadyResponse") = []
{
    auto server = TricklingServer(piecesOutlastingTenGaps, steadyGap, false);

    auto req = Request(server.url());
    req.idleTimeout = tenSteadyGaps;

    auto started = eacp::Time::Deadline {tenSteadyGaps};
    auto res = responseOffTheLoop([&] { return req.perform(); });

    check(res.error.empty());
    check(res.statusCode == 200);
    check(res.content.size() == (size_t) server.bodySize());
    check(started.expired());
};

auto tIdleFiresOnStalledDownload =
    test("HttpTimeout/idleTimeoutFiresWhenADownloadStalls") = []
{
    auto server = TricklingServer(4, MS {0}, true);

    auto progress = DownloadProgress();
    auto req = Request(server.url());
    req.idleTimeout = aLimitThatFires;
    req.progress = &progress;

    const auto temporary = eacp::TemporaryFile {"-timeout-idle-stalled"};
    const auto destination = temporary.path().str();
    auto outcome =
        performAgainstStall(server, [&] { return req.downloadTo(destination); });

    check(outcome.gaveUpEarly);
    check(!outcome.response.error.empty());
    check(progress.done.load());
};

auto tIdleSparesSteadyDownload =
    test("HttpTimeout/idleTimeoutSparesASlowButSteadyDownload") = []
{
    auto server = TricklingServer(piecesOutlastingTenGaps, steadyGap, false);

    auto progress = DownloadProgress();
    auto req = Request(server.url());
    req.idleTimeout = tenSteadyGaps;
    req.progress = &progress;

    const auto temporary = eacp::TemporaryFile {"-timeout-idle-steady"};
    const auto destination = temporary.path().str();
    auto res = responseOffTheLoop([&] { return req.downloadTo(destination); });

    check(res.error.empty());
    check(res.statusCode == 200);
    check(progress.bytesReceived.load() == server.bodySize());

    check(eacp::File {temporary.path()}.size() == (std::uint64_t) server.bodySize());
};

// Connecting to loopback is immediate, so this pins down the other half: a
// connect limit far shorter than the transfer does not cut a response short
// once it is flowing. Making a connect hang on purpose takes a blackholed
// address, which no runner can promise.
auto tConnectSparesLongTransfer =
    test("HttpTimeout/connectTimeoutDoesNotLimitTheTransfer") = []
{
    auto server = TricklingServer(piecesOutlastingTenGaps, steadyGap, false);

    auto req = Request(server.url());
    req.connectTimeout = tenSteadyGaps;

    auto res = responseOffTheLoop([&] { return req.perform(); });

    check(res.error.empty());
    check(res.statusCode == 200);
    check(res.content.size() == (size_t) server.bodySize());
};

auto tConnectFailsFast = test("HttpTimeout/connectTimeoutStillReportsRefusal") = []
{
    auto req = Request("http://127.0.0.1:1/refused");
    req.connectTimeout = MS {500};

    auto res = responseOffTheLoop([&] { return req.perform(); });

    check(!res.error.empty());
    check(res.statusCode == 0);
};

// WinHTTP sends the body a slice at a time under an idle limit, so this is a
// large upload going through that path and arriving whole.
constexpr auto anUploadOfSeveralSlices = std::size_t {256 * 1024};

auto tIdleUploadArrivesWhole =
    test("HttpTimeout/uploadUnderAnIdleLimitArrivesWhole") = []
{
    auto server = Server(threadPoolOptions());
    auto received = std::atomic<std::size_t> {0};

    auto handler = [&](const Request& req)
    {
        received = req.body.size();
        return okResponse();
    };
    check(server.listen(0, handler));

    auto req = Request::post(urlOf(server, "/upload"),
                             std::string(anUploadOfSeveralSlices, 'u'));
    req.idleTimeout = MS {2000};

    auto res = runOnWorkerThread(server, [&] { return req.perform(); });

    check(res.error.empty());
    check(res.statusCode == 200);
    check(received == anUploadOfSeveralSlices);
};

constexpr auto anUploadPastCurlsExpectThreshold = std::size_t {2 * 1024 * 1024};

auto tLargeUploadSkipsContinue =
    test("HttpTimeout/largeUploadDoesNotWaitForAContinue") = []
{
    auto server = Server(threadPoolOptions());
    auto received = std::atomic<std::size_t> {0};
    auto askedForAContinue = std::atomic<bool> {false};

    auto handler = [&](const Request& req)
    {
        received = req.body.size();
        askedForAContinue = req.hasHeader("Expect");
        return okResponse();
    };
    check(server.listen(0, handler));

    auto req = Request::post(urlOf(server, "/upload"),
                             std::string(anUploadPastCurlsExpectThreshold, 'u'));

    auto res = runOnWorkerThread(server, [&] { return req.perform(); });

    check(res.error.empty());
    check(res.statusCode == 200);
    check(received == anUploadPastCurlsExpectThreshold);
    check(!askedForAContinue.load());
};

namespace
{
// Far longer than the tests wait, so only the cancel can end the transfer.
constexpr auto anIdleLimitTheCancelMustBeat = MS {30000};

// Each backend looks at the cancel flag every few tens of milliseconds while
// a transfer is stalled; the bound leaves room for a loaded runner's stalls.
constexpr auto promptlyAfterTheCancelMs = 1500.0;

struct CancelledOutcome
{
    Response response;
    double afterTheCancelMs = 0.0;
};

// Cancels from another thread once the transfer has stalled, and measures how
// long the call took to return after that.
CancelledOutcome cancelDuringStall(TricklingServer& server,
                                   DownloadProgress& progress,
                                   const std::function<Response()>& perform)
{
    auto outcome = CancelledOutcome();
    auto sinceStart = eacp::Time::Stopwatch();
    auto cancelledAtMs = 0.0;

    auto cancelLater = [&]
    {
        server.reachedTheStall.wait();
        eacp::Time::sleep(steadyGap);
        cancelledAtMs = sinceStart.elapsedMilliseconds();
        progress.cancel.store(true);
    };

    auto timed = [&]
    {
        auto canceller = eacp::Threads::Thread(cancelLater);
        auto res = perform();
        auto returnedAtMs = sinceStart.elapsedMilliseconds();

        canceller.join();
        server.stalled.open();

        outcome.afterTheCancelMs = returnedAtMs - cancelledAtMs;
        return res;
    };

    outcome.response = responseOffTheLoop(timed);
    return outcome;
}
} // namespace

auto tCancelEndsStalledRequest =
    test("HttpTimeout/cancelEndsAStalledRequestPromptly") = []
{
    auto server = TricklingServer(4, MS {0}, true);

    auto progress = DownloadProgress();
    auto req = Request(server.url());
    req.idleTimeout = anIdleLimitTheCancelMustBeat;
    req.progress = &progress;

    auto perform = [&] { return req.perform(); };
    auto outcome = cancelDuringStall(server, progress, perform);

    check(outcome.afterTheCancelMs >= 0);
    check(outcome.afterTheCancelMs < promptlyAfterTheCancelMs);
    check(!outcome.response.error.empty());
    check(outcome.response.statusCode == 0);
};

auto tCancelEndsStalledDownload =
    test("HttpTimeout/cancelEndsAStalledDownloadPromptly") = []
{
    auto server = TricklingServer(4, MS {0}, true);

    auto progress = DownloadProgress();
    auto req = Request(server.url());
    req.idleTimeout = anIdleLimitTheCancelMustBeat;
    req.progress = &progress;

    const auto temporary = eacp::TemporaryFile {"-cancel-stalled"};
    const auto destination = temporary.path().str();
    auto outcome = cancelDuringStall(
        server, progress, [&] { return req.downloadTo(destination); });

    check(outcome.afterTheCancelMs >= 0);
    check(outcome.afterTheCancelMs < promptlyAfterTheCancelMs);
    check(!outcome.response.error.empty());
    check(outcome.response.statusCode == 0);
    check(progress.done.load());
};

#if !defined(_WIN32)
namespace
{
// A listening socket whose accept queue is full drops the SYNs that follow,
// on macOS and Linux alike, so a connect to it hangs the way one to a
// blackholed address does - without needing such an address. Windows refuses
// instead, which is why this is POSIX only.
class FullBacklogListener
{
public:
    FullBacklogListener()
    {
        listening = ::socket(AF_INET, SOCK_STREAM, 0);

        auto address = loopback(0);
        ::bind(listening, (sockaddr*) &address, sizeof(address));
        ::listen(listening, 0);

        auto length = (socklen_t) sizeof(address);
        ::getsockname(listening, (sockaddr*) &address, &length);
        port = ntohs(address.sin_port);

        for (auto i = 0; i < 8; ++i)
            fillers.push_back(connectWithoutWaiting());

        eacp::Time::sleep(MS {100});
    }

    ~FullBacklogListener()
    {
        for (auto fd: fillers)
            ::close(fd);

        ::close(listening);
    }

    std::string url() const { return baseUrl(port) + "/never"; }

private:
    static sockaddr_in loopback(int portToUse)
    {
        auto address = sockaddr_in();
        address.sin_family = AF_INET;
        address.sin_port = htons((uint16_t) portToUse);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        return address;
    }

    int connectWithoutWaiting() const
    {
        auto fd = ::socket(AF_INET, SOCK_STREAM, 0);
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);

        auto address = loopback(port);
        ::connect(fd, (sockaddr*) &address, sizeof(address));
        return fd;
    }

    int listening = -1;
    int port = 0;
    eacp::Vector<int> fillers;
};
} // namespace

auto tConnectTimeoutFires =
    test("HttpTimeout/connectTimeoutFiresOnAHungConnect") = []
{
    auto listener = FullBacklogListener();

    auto req = Request(listener.url());
    req.connectTimeout = tenSteadyGaps;

    auto atLeastTheLimit = eacp::Time::Deadline {MS {150}};
    auto withinTheBound = eacp::Time::Deadline {withinALoadedRunnersStalls};
    auto res = responseOffTheLoop([&] { return req.perform(); });

    check(!res.error.empty());
    check(res.statusCode == 0);
    check(atLeastTheLimit.expired());
    check(!withinTheBound.expired());
};
#endif
