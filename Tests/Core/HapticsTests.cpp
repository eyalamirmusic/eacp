#include "Common.h"

#include <eacp/Core/App/Haptics.h>

#include <cmath>
#include <limits>

// Haptics without hardware: availability per platform, the clamping and the
// platform mappings every lane can pin down, and a Player standing in for the
// platform to see what each call plays and on which thread. What a tap feels
// like is checked by hand with Apps/UI/HapticsDemo.

using namespace nano;
using namespace eacp;

namespace HapticsTests
{
using Haptics::Feedback;
using Haptics::Impact;
using Haptics::Notification;
using Haptics::Detail::MacPattern;

struct Played
{
    Vector<Feedback> taps;
    Vector<int> onMainThread;
};

// Installs a Player recording into `played` and restores the platform's own on
// the way out, so a failing case never leaves the recorder in place.
struct PlayerIsolation
{
    explicit PlayerIsolation(Played& played)
    {
        Haptics::setPlayer(
            [&played](const Feedback& feedback)
            {
                played.taps.add(feedback);
                played.onMainThread.add(Threads::isMainThread() ? 1 : 0);
            });
    }

    ~PlayerIsolation() { Haptics::setPlayer(nullptr); }
};

bool nearlyEqual(float a, float b)
{
    return std::abs(a - b) < 1e-6f;
}

Feedback impactOf(Impact style)
{
    auto feedback = Feedback {};
    feedback.impact = style;
    return feedback;
}

Feedback ofKind(Feedback::Kind kind)
{
    auto feedback = Feedback {};
    feedback.kind = kind;
    return feedback;
}

auto tAvailability = test("Haptics/isAvailableOnlyWhereThePlatformHasABackend") = []
{
    if (Platform::isMac())
        check(Haptics::isAvailable());
    else if (!Platform::isIOS())
        check(!Haptics::isAvailable());
};

auto tClampUnit = test("Haptics/clampUnitKeepsValuesWithinZeroAndOne") = []
{
    check(nearlyEqual(Haptics::Detail::clampUnit(0.25f), 0.25f));
    check(nearlyEqual(Haptics::Detail::clampUnit(-1.f), 0.f));
    check(nearlyEqual(Haptics::Detail::clampUnit(3.f), 1.f));
    check(nearlyEqual(
        Haptics::Detail::clampUnit(std::numeric_limits<float>::quiet_NaN()), 0.f));
    check(nearlyEqual(
        Haptics::Detail::clampUnit(std::numeric_limits<float>::infinity()), 1.f));
};

auto tResolve = test("Haptics/resolveClampsIntensityAndSharpnessOnly") = []
{
    auto feedback = Feedback {};
    feedback.kind = Feedback::Kind::notification;
    feedback.notification = Notification::error;
    feedback.intensity = 2.f;
    feedback.sharpness = -0.5f;

    auto resolved = Haptics::Detail::resolve(feedback);

    check(resolved.kind == Feedback::Kind::notification);
    check(resolved.notification == Notification::error);
    check(nearlyEqual(resolved.intensity, 1.f));
    check(nearlyEqual(resolved.sharpness, 0.f));
};

auto tTransientImpact = test("Haptics/aTransientFallsBackToTheNearestImpact") = []
{
    using Haptics::Detail::impactForTransient;

    check(impactForTransient(0.5f, 0.9f) == Impact::rigid);
    check(impactForTransient(0.5f, 0.1f) == Impact::soft);
    check(impactForTransient(0.1f, 0.5f) == Impact::light);
    check(impactForTransient(0.5f, 0.5f) == Impact::medium);
    check(impactForTransient(0.9f, 0.5f) == Impact::heavy);
    check(impactForTransient(5.f, 5.f) == Impact::rigid);
    check(impactForTransient(-1.f, std::numeric_limits<float>::quiet_NaN())
          == Impact::soft);
};

auto tMacPatterns = test("Haptics/macOSPlaysEachTapAsOneOfItsThreePatterns") = []
{
    using Haptics::Detail::macPatternFor;

    check(macPatternFor(ofKind(Feedback::Kind::selection)) == MacPattern::alignment);
    check(macPatternFor(ofKind(Feedback::Kind::notification))
          == MacPattern::generic);

    check(macPatternFor(impactOf(Impact::light)) == MacPattern::generic);
    check(macPatternFor(impactOf(Impact::medium)) == MacPattern::generic);
    check(macPatternFor(impactOf(Impact::soft)) == MacPattern::generic);
    check(macPatternFor(impactOf(Impact::heavy)) == MacPattern::levelChange);
    check(macPatternFor(impactOf(Impact::rigid)) == MacPattern::levelChange);

    auto sharp = ofKind(Feedback::Kind::transient);
    sharp.sharpness = 1.f;
    check(macPatternFor(sharp) == MacPattern::levelChange);

    auto dull = ofKind(Feedback::Kind::transient);
    dull.sharpness = 0.f;
    check(macPatternFor(dull) == MacPattern::generic);
};

auto tPlayerSeesEachCall = test("Haptics/eachCallIsPlayedAtOnceOnTheMainThread") = []
{
    auto played = Played {};
    auto isolation = PlayerIsolation {played};

    Haptics::impact(Impact::heavy, 0.75f);
    Haptics::selection();
    Haptics::notify(Notification::warning);
    Haptics::transient(1.5f, 0.25f);

    check(played.taps.size() == 4);

    if (played.taps.size() != 4)
        return;

    check(played.taps[0].kind == Feedback::Kind::impact);
    check(played.taps[0].impact == Impact::heavy);
    check(nearlyEqual(played.taps[0].intensity, 0.75f));

    check(played.taps[1].kind == Feedback::Kind::selection);

    check(played.taps[2].kind == Feedback::Kind::notification);
    check(played.taps[2].notification == Notification::warning);

    check(played.taps[3].kind == Feedback::Kind::transient);
    check(nearlyEqual(played.taps[3].intensity, 1.f));
    check(nearlyEqual(played.taps[3].sharpness, 0.25f));

    for (auto onMain: played.onMainThread)
        check(onMain == 1);
};

auto tWorkerTap = test("Haptics/aWorkerThreadsTapIsPlayedOnTheMainThread") = []
{
    if (!Platform::hasThreads())
        return;

    auto played = Played {};
    auto isolation = PlayerIsolation {played};
    auto worker = Threads::Thread();

    auto poll = Threads::Timer(
        [&]
        {
            if (!played.taps.empty())
                Threads::stopEventLoop();
        },
        Time::MS {5});

    Threads::runEventLoopFor(
        Time::MS {2000},
        [&] { worker.start([] { Haptics::impact(Impact::rigid, 0.5f); }); });

    worker.join();

    check(played.taps.size() == 1);
    check(played.onMainThread.size() == 1 && played.onMainThread[0] == 1);
};

// Without a Player each call reaches the platform's own backend, which must
// accept every kind of tap wherever it is built, available or not.
auto tPlatformBackend = test("Haptics/thePlatformBackendAcceptsEveryTap") = []
{
    Haptics::prepare();

    for (auto style:
         {Impact::light, Impact::medium, Impact::heavy, Impact::soft, Impact::rigid})
        Haptics::impact(style, 0.5f);

    Haptics::selection();

    for (auto type:
         {Notification::success, Notification::warning, Notification::error})
        Haptics::notify(type);

    Haptics::transient(0.8f, 0.9f);
    Haptics::transient(0.2f, 0.1f);
};
} // namespace HapticsTests
