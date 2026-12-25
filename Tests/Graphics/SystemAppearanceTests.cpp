#include "Common.h"

#include <eacp/Graphics/Helpers/SystemAppearanceChanges.h>

// What an appearance observer reports: a real change once, and nothing for an
// announcement that leaves the setting where it was.

namespace SystemAppearanceTests
{
using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

auto tReportsEachChange = test("SystemAppearance/reportsEachChangeOnce") = []
{
    auto calls = 0;
    auto dark = false;
    auto changes = SystemAppearanceChanges {false,
                                            [&](bool isDark)
                                            {
                                                ++calls;
                                                dark = isDark;
                                            }};

    changes.update(false);
    check(calls == 0);

    changes.update(true);
    changes.update(true);
    check(calls == 1);
    check(dark);

    changes.update(false);
    check(calls == 2);
    check(!dark);
};

auto tSilentWithoutAChange =
    test("SystemAppearance/announcingTheSameAppearanceIsSilent") = []
{
    auto calls = 0;
    auto observer = SystemAppearanceObserver {[&calls](bool) { ++calls; }};

    systemAppearanceAnnouncements().trigger();
    check(calls == 0);
};
} // namespace SystemAppearanceTests
