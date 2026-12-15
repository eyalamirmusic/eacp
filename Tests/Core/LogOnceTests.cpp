#include <eacp/TestSupport/LogCapture.h>
#include "Common.h"
#include <eacp/TestSupport/Gate.h>

#include <atomic>
#include <string>
#include <string_view>
#include <vector>

using namespace nano;
using namespace eacp::Testing;

namespace LogOnceTests
{
using eacp::Threads::Thread;

constexpr auto racingThreads = 16;

// All of them released at once, so they reach the body together. Without
// threads (the web) each body runs in turn on this one.
template <typename Body>
void raceOnThreads(int count, Body body)
{
    if (!eacp::Platform::hasThreads())
    {
        for (auto i = 0; i < count; ++i)
            body(i);

        return;
    }

    auto start = Gate {};
    auto threads = std::vector<Thread> {};

    for (auto i = 0; i < count; ++i)
        threads.emplace_back(
            [&start, &body, i]
            {
                start.wait();
                body(i);
            });

    start.open();

    for (auto& thread: threads)
        thread.join();
}

void logFromTheRacedSite()
{
    LOG_ONCE("logOnce-raced-site");
}

void logFromTheFirstSite()
{
    LOG_ONCE("logOnce-first-site");
}

void logFromTheSecondSite()
{
    LOGF_ONCE("logOnce-second-site {}", 2);
}

void logFromTheRacedFormattedSite()
{
    LOGF_ONCE("logOnce-raced-formatted-site 0x{:04X}", 255);
}

auto tOnceFlagClaimedOnce = test("LogOnce/aOnceFlagIsClaimedOnceAcrossThreads") = []
{
    for (auto round = 0; round < 50; ++round)
    {
        auto flag = eacp::Logging::OnceFlag {};
        auto claims = std::atomic<int> {0};

        raceOnThreads(racingThreads,
                      [&](int)
                      {
                          if (flag.claim())
                              ++claims;
                      });

        check(claims.load() == 1);
        check(!flag.claim());
    }
};

auto tOneSiteManyThreads = test("LogOnce/oneSiteHitFromManyThreadsLogsOnce") = []
{
    auto log = LogCapture {};

    raceOnThreads(racingThreads, [](int) { logFromTheRacedSite(); });
    logFromTheRacedSite();

    check(log.count("logOnce-raced-site") == 1);
};

auto tFormattedSiteManyThreads =
    test("LogOnce/aFormattedSiteHitFromManyThreadsLogsOnce") = []
{
    auto log = LogCapture {};

    raceOnThreads(racingThreads, [](int) { logFromTheRacedFormattedSite(); });

    check(log.count("logOnce-raced-formatted-site 0x00FF") == 1);
};

auto tTwoSitesEachOnce = test("LogOnce/twoSitesEachLogOnce") = []
{
    auto log = LogCapture {};

    for (auto i = 0; i < 3; ++i)
    {
        logFromTheFirstSite();
        logFromTheSecondSite();
    }

    check(log.count("logOnce-first-site") == 1);
    check(log.count("logOnce-second-site 2") == 1);
};

auto tArgumentsEvaluatedOnce =
    test("LogOnce/argumentsAreEvaluatedOnlyWhenLogged") = []
{
    auto log = LogCapture {};
    auto evaluations = 0;
    auto describe = [&evaluations]
    {
        ++evaluations;
        return std::string {"logOnce-evaluated"};
    };

    for (auto i = 0; i < 4; ++i)
        LOG_ONCE(describe());

    check(evaluations == 1);
    check(log.count("logOnce-evaluated") == 1);
};

auto tOnceSetPerKey = test("LogOnce/aOnceSetClaimsEachKeyOnce") = []
{
    auto set = eacp::Logging::OnceSet {};

    check(set.claim("alpha"));
    check(set.claim("beta"));
    check(!set.claim("alpha"));
    check(!set.claim(std::string {"beta"}));
    check(set.claim(""));
    check(!set.claim(""));
};

auto tOnceSetConcurrent = test("LogOnce/aOnceSetLogsOncePerKeyAcrossThreads") = []
{
    constexpr auto keyCount = 4;

    auto log = LogCapture {};
    auto set = eacp::Logging::OnceSet {};
    auto claims = std::vector<std::atomic<int>>(keyCount);

    raceOnThreads(racingThreads,
                  [&](int thread)
                  {
                      for (auto pass = 0; pass < keyCount; ++pass)
                      {
                          auto key = (thread + pass) % keyCount;

                          if (set.claim(eacp::Strings::concat("logOnce-key-", key)))
                          {
                              ++claims[static_cast<std::size_t>(key)];
                              eacp::LOG("logOnce-key-", key, "-logged");
                          }
                      }
                  });

    for (auto key = 0; key < keyCount; ++key)
    {
        check(claims[static_cast<std::size_t>(key)].load() == 1);
        check(log.count(eacp::Strings::concat("logOnce-key-", key, "-logged")) == 1);
    }
};
} // namespace LogOnceTests
