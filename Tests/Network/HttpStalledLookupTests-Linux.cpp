#include "Common.h"

#include <curl/curlver.h>

#include <dlfcn.h>
#include <netdb.h>

#if LIBCURL_VERSION_NUM >= 0x075700

using namespace nano;

namespace HttpStalledLookupTests
{
using eacp::HTTP::Request;
using eacp::HTTP::Response;
using eacp::Threads::Mutex;
using eacp::Threads::ScopedLock;
using eacp::Time::MS;

constexpr auto stalledHost = std::string_view {"stalled-lookup.invalid"};

// Leaves a loaded runner time to start the lookup before the limit fires.
constexpr auto limitOutlastingTheLookupsStart = MS {500};

struct StalledLookup
{
    int stall()
    {
        ++started;
        answer.wait();
        ++ended;
        return EAI_FAIL;
    }

    bool hasNoneRunning() const { return ended.load() == started.load(); }

    Gate answer;
    std::atomic<int> started {0};
    std::atomic<int> ended {0};
};

Mutex currentLookupMutex;
std::shared_ptr<StalledLookup> currentLookup;

std::shared_ptr<StalledLookup> lookupToStall(const char* host)
{
    if (host == nullptr || host != stalledHost)
        return {};

    auto lock = ScopedLock(currentLookupMutex);
    return currentLookup;
}

std::shared_ptr<StalledLookup> stallLookups()
{
    auto lock = ScopedLock(currentLookupMutex);
    currentLookup = std::make_shared<StalledLookup>();
    return currentLookup;
}

Request requestToTheStalledHost()
{
    return Request(eacp::Strings::format("http://{}/", stalledHost));
}

void checkEndsBeforeTheLookup(const std::function<Response()>& perform)
{
    auto lookup = stallLookups();
    auto res = Response();
    auto lookupsStarted = 0;
    auto lookupsEnded = 0;

    auto performed = runOffTheLoop(
        [&]
        {
            res = perform();
            lookupsStarted = lookup->started.load();
            lookupsEnded = lookup->ended.load();
        },
        threadTestBound * 2);

    lookup->answer.open();
    eacp::Threads::runEventLoopUntil([&] { return lookup->hasNoneRunning(); },
                                     threadTestBound);

    check(performed);
    check(lookupsStarted > 0);
    check(lookupsEnded == 0);
    check(!res.error.empty());
    check(res.statusCode == 0);
}

auto tTimeoutHolds = test("HttpStalledLookup/timeoutEndsARequest") = []
{
    auto req = requestToTheStalledHost();
    req.timeout = limitOutlastingTheLookupsStart;

    checkEndsBeforeTheLookup([&] { return req.perform(); });
};

auto tConnectTimeoutHolds = test("HttpStalledLookup/connectTimeoutEndsARequest") = []
{
    auto req = requestToTheStalledHost();
    req.connectTimeout = limitOutlastingTheLookupsStart;

    checkEndsBeforeTheLookup([&] { return req.perform(); });
};

auto tStreamTimeoutHolds = test("HttpStalledLookup/timeoutEndsAStreamedRequest") = []
{
    auto req = requestToTheStalledHost();
    req.timeout = limitOutlastingTheLookupsStart;

    checkEndsBeforeTheLookup([&] { return eacp::HTTP::performStreaming(req, {}); });
};

auto tDownloadTimeoutHolds =
    test("HttpStalledLookup/timeoutEndsAWatchedDownload") = []
{
    auto progress = eacp::HTTP::DownloadProgress();
    auto req = requestToTheStalledHost();
    req.timeout = limitOutlastingTheLookupsStart;
    req.progress = &progress;

    const auto temporary = eacp::TemporaryFile {"-stalled-lookup"};
    const auto destination = temporary.path().str();

    checkEndsBeforeTheLookup([&] { return req.downloadTo(destination); });
};
} // namespace HttpStalledLookupTests

// Takes the place of libc's for the whole executable, libcurl included.
extern "C" __attribute__((visibility("default"))) int getaddrinfo(
    const char* host, const char* service, const addrinfo* hints, addrinfo** result)
{
    if (auto lookup = HttpStalledLookupTests::lookupToStall(host))
        return lookup->stall();

    static auto* fromLibc =
        reinterpret_cast<decltype(&getaddrinfo)>(dlsym(RTLD_NEXT, "getaddrinfo"));
    return fromLibc(host, service, hints, result);
}

#endif
