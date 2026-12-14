#include "Common.h"

#include <eacp/Core/Platform/Platform.h>

#include <array>

// The system chrome a window holds - status bar, home indicator, deferred
// edges, orientations - as values: the orientation set's arithmetic, a
// window starting from its options and reading back what it was set to, and
// which calls each platform says it acts on. What UIKit makes of the values
// is SystemChromeTests-iOS.mm's.

namespace SystemChromeTests
{
using namespace nano;
using namespace eacp::Graphics;
using enum InterfaceOrientation;

namespace
{
constexpr auto everyOrientation =
    std::array {Portrait, PortraitUpsideDown, LandscapeLeft, LandscapeRight};

bool containsExactly(InterfaceOrientations set,
                     std::initializer_list<InterfaceOrientation> expected)
{
    for (auto orientation: everyOrientation)
    {
        auto isExpected = false;

        for (auto wanted: expected)
            isExpected = isExpected || wanted == orientation;

        if (set.contains(orientation) != isExpected)
            return false;
    }

    return true;
}
} // namespace

static_assert(InterfaceOrientations {}.isEmpty());
static_assert(!InterfaceOrientations::all().isEmpty());
static_assert(InterfaceOrientations::portrait() == InterfaceOrientations {Portrait});

auto tNamedSets = test("SystemChrome/namedOrientationSets") = []
{
    check(containsExactly(
        InterfaceOrientations::all(),
        {Portrait, PortraitUpsideDown, LandscapeLeft, LandscapeRight}));
    check(containsExactly(InterfaceOrientations::allButUpsideDown(),
                          {Portrait, LandscapeLeft, LandscapeRight}));
    check(containsExactly(InterfaceOrientations::portrait(), {Portrait}));
    check(containsExactly(InterfaceOrientations::landscape(),
                          {LandscapeLeft, LandscapeRight}));
    check(containsExactly({}, {}));
};

auto tWithAndIntersection = test("SystemChrome/withAndIntersection") = []
{
    auto set = InterfaceOrientations::portrait().with(LandscapeRight);
    check(containsExactly(set, {Portrait, LandscapeRight}));
    check(set.with(Portrait) == set);

    check(containsExactly(set.intersection(InterfaceOrientations::landscape()),
                          {LandscapeRight}));
    check(set.intersection({PortraitUpsideDown}).isEmpty());
};

// A window asks only for what the app declares, and never for nothing: UIKit
// raises when the two do not overlap.
auto tWithinTheAppsOrientations = test("SystemChrome/withinTheAppsOrientations") = []
{
    auto app = InterfaceOrientations::allButUpsideDown();

    check(InterfaceOrientations::all().within(app) == app);
    check(InterfaceOrientations::landscape().within(app)
          == InterfaceOrientations::landscape());
    check(InterfaceOrientations {LandscapeLeft}.within(app)
          == InterfaceOrientations {LandscapeLeft});

    check(InterfaceOrientations {PortraitUpsideDown}.within(app) == app);
    check(InterfaceOrientations {}.within(app) == app);
    check(
        InterfaceOrientations::landscape().within(InterfaceOrientations::portrait())
        == InterfaceOrientations::portrait());
};

auto tScreenEdges = test("SystemChrome/screenEdges") = []
{
    check(!ScreenEdges {}.any());
    check(ScreenEdges {.bottom = true}.any());
    check(ScreenEdges::all() == ScreenEdges {true, true, true, true});
    check(ScreenEdges {.top = true} != ScreenEdges {.bottom = true});
};

auto tOptionsDefaults = test("SystemChrome/optionsDefaults") = []
{
    auto options = WindowOptions {};

    check(options.statusBar == SystemStatusBar::Hidden);
    check(!options.homeIndicatorAutoHidden);
    check(!options.deferredSystemGestureEdges.any());
    check(options.supportedOrientations == InterfaceOrientations::all());
};

auto tWindowStartsFromItsOptions =
    test("SystemChrome/windowStartsFromItsOptions") = []
{
    auto window =
        Window {{.statusBar = SystemStatusBar::LightText,
                 .homeIndicatorAutoHidden = true,
                 .deferredSystemGestureEdges = {.bottom = true},
                 .supportedOrientations = InterfaceOrientations::landscape()}};

    check(window.getStatusBar() == SystemStatusBar::LightText);
    check(window.isHomeIndicatorAutoHidden());
    check(window.getSystemGestureDeferredEdges() == ScreenEdges {.bottom = true});
    check(window.getSupportedOrientations() == InterfaceOrientations::landscape());
};

// Every platform keeps what it is given, whether or not it acts on it, so an
// app reads its own state back without a shadow copy.
auto tSettersReadBack = test("SystemChrome/settersReadBack") = []
{
    auto window = Window {};

    window.setStatusBar(SystemStatusBar::DarkText);
    check(window.getStatusBar() == SystemStatusBar::DarkText);

    window.setStatusBar(SystemStatusBar::Hidden);
    check(window.getStatusBar() == SystemStatusBar::Hidden);

    window.setHomeIndicatorAutoHidden(true);
    check(window.isHomeIndicatorAutoHidden());

    window.setHomeIndicatorAutoHidden(false);
    check(!window.isHomeIndicatorAutoHidden());

    window.setSystemGestureDeferredEdges(ScreenEdges::all());
    check(window.getSystemGestureDeferredEdges() == ScreenEdges::all());

    window.setSupportedOrientations(InterfaceOrientations::portrait());
    check(window.getSupportedOrientations() == InterfaceOrientations::portrait());

    window.setSupportedOrientations(InterfaceOrientations::all());
    check(window.getSupportedOrientations() == InterfaceOrientations::all());
};

// Only iOS has a way up of its own; elsewhere there is nothing to lock to, and
// locking leaves the orientations as they were.
auto tLockToCurrent = test("SystemChrome/lockToCurrent") = []
{
    auto window =
        Window {{.supportedOrientations = InterfaceOrientations::landscape()}};
    auto current = window.getInterfaceOrientation();

    window.lockOrientationToCurrent();

    if (current)
        check(window.getSupportedOrientations() == InterfaceOrientations {*current});
    else
        check(window.getSupportedOrientations()
              == InterfaceOrientations::landscape());

    if (!eacp::Platform::isIOS())
        check(!current.has_value());
};

auto tSupportByPlatform = test("SystemChrome/supportByPlatform") = []
{
    auto support = getSystemChromeSupport();

    check(support.statusBar == eacp::Platform::isIOS());
    check(support.homeIndicator == eacp::Platform::isIOS());
    check(support.systemGestureEdges == eacp::Platform::isIOS());

    if (!eacp::Platform::isIOS())
        check(!support.orientationLock);
};
} // namespace SystemChromeTests
