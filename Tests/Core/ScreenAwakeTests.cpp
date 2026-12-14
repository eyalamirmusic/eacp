#include "Common.h"

#include <eacp/Core/App/ScreenAwake.h>

#include <optional>
#include <type_traits>

// Holder counting, the same on every platform: canKeepScreenAwake() decides
// whether the platform is told, never whether a holder counts. Where there is
// a backend these really keep the screen awake for the moment each holder
// lives.

using namespace nano;
using namespace eacp;

auto tScreenAwakeAvailabilityIsBool =
    test("ScreenAwake/canKeepScreenAwakeReturnsBool") = []
{
    static_assert(std::is_same_v<decltype(Apps::canKeepScreenAwake()), bool>);

    auto supported = Apps::canKeepScreenAwake();
    check(supported || !supported);
};

auto tScreenAwakeNoHolderNotAwake = test("ScreenAwake/notKeptAwakeWithNoHolder") = []
{ check(!Apps::isScreenKeptAwake()); };

auto tScreenAwakeWhileAnyHolderLives =
    test("ScreenAwake/keptAwakeWhileAnyHolderLives") = []
{
    {
        auto first = std::optional<Apps::KeepScreenAwake> {std::in_place};
        check(Apps::isScreenKeptAwake());

        {
            auto second = Apps::KeepScreenAwake {};
            check(Apps::isScreenKeptAwake());
        }

        check(Apps::isScreenKeptAwake());

        first.reset();
        check(!Apps::isScreenKeptAwake());
    }

    {
        auto first = std::optional<Apps::KeepScreenAwake> {std::in_place};
        auto second = std::optional<Apps::KeepScreenAwake> {std::in_place};

        first.reset();
        check(Apps::isScreenKeptAwake());

        second.reset();
        check(!Apps::isScreenKeptAwake());
    }
};

auto tScreenAwakeMovedFromHoldsNothing =
    test("ScreenAwake/aMovedFromHolderHoldsNothing") = []
{
    auto moved = std::optional<Apps::KeepScreenAwake> {};

    {
        auto original = Apps::KeepScreenAwake {};
        moved.emplace(std::move(original));
    }

    check(Apps::isScreenKeptAwake());

    moved.reset();
    check(!Apps::isScreenKeptAwake());
};

auto tScreenAwakeMoveAssignReleasesTarget =
    test("ScreenAwake/moveAssigningReleasesWhatTheTargetHeld") = []
{
    {
        auto target = Apps::KeepScreenAwake {};

        {
            auto source = Apps::KeepScreenAwake {};
            target = std::move(source);
            check(Apps::isScreenKeptAwake());
        }

        check(Apps::isScreenKeptAwake());
    }

    check(!Apps::isScreenKeptAwake());
};

auto tScreenAwakeFromWorkerThread =
    test("ScreenAwake/aWorkerThreadsHolderCounts") = []
{
    if (!Platform::hasThreads())
        return;

    auto held = std::optional<Apps::KeepScreenAwake> {};
    auto worker = Threads::Thread();

    worker.start([&] { held.emplace(); });
    worker.join();

    check(Apps::isScreenKeptAwake());

    worker.start([&] { held.reset(); });
    worker.join();

    check(!Apps::isScreenKeptAwake());
    check(Threads::flushMessageThread());
};
