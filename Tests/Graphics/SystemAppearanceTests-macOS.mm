#import <AppKit/AppKit.h>

#include "Common.h"

// The AppKit half of SystemAppearanceTests: NSApp's effectiveAppearance
// reaching an observer, and no longer reaching a destroyed one.

namespace SystemAppearanceMacOSTests
{
using namespace nano;
using namespace eacp::Graphics;

namespace
{
struct ScopedAppAppearance
{
    ScopedAppAppearance() { [previous retain]; }

    ~ScopedAppAppearance()
    {
        NSApp.appearance = previous;
        [previous release];
    }

    ScopedAppAppearance(const ScopedAppAppearance&) = delete;
    ScopedAppAppearance& operator=(const ScopedAppAppearance&) = delete;

    void set(NSAppearanceName name)
    {
        NSApp.appearance = [NSAppearance appearanceNamed:name];
    }

    NSAppearance* previous = NSApp.appearance;
};
} // namespace

auto tFollowsTheApp = test("SystemAppearanceMacOS/followsEffectiveAppearance") = []
{
    auto appearance = ScopedAppAppearance {};
    appearance.set(NSAppearanceNameAqua);

    auto calls = 0;
    auto dark = false;

    {
        auto observer = SystemAppearanceObserver {[&](bool isDark)
                                                  {
                                                      ++calls;
                                                      dark = isDark;
                                                  }};

        appearance.set(NSAppearanceNameDarkAqua);
        check(calls == 1);
        check(dark);

        appearance.set(NSAppearanceNameVibrantDark);
        check(calls == 1);

        appearance.set(NSAppearanceNameAqua);
        check(calls == 2);
        check(!dark);
    }

    appearance.set(NSAppearanceNameDarkAqua);
    check(calls == 2);
};
} // namespace SystemAppearanceMacOSTests
