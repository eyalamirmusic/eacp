#include "Common.h"

namespace SystemTextSizeTests
{
using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

auto tDefaultSizes = test("SystemTextSize/defaultsAreTheIOSDefaultSetting") = []
{
    auto fonts = SystemTextFonts {};

    check(fonts.body == SystemTextFont {17.f, 400});
    check(fonts.headline == SystemTextFont {17.f, 600});
    check(fonts.largeTitle.pointSize == 34.f);
    check(fonts.caption2.pointSize == 11.f);
};

auto tLiveSizes = test("SystemTextSize/onlyIOSLeavesTheDefaults") = []
{
    auto fonts = getSystemTextFonts();

    check(fonts.body.pointSize > 0.f);
    check(fonts.headline.weight == 600);

    if (!Platform::isIOS())
        check(fonts == SystemTextFonts {});
};

auto tSilentWithoutAChange = test("SystemTextSize/silentWithoutAChange") = []
{
    auto calls = 0;

    {
        auto observer =
            SystemTextSizeObserver {[&](const SystemTextFonts&) { ++calls; }};
    }

    check(calls == 0);
};
} // namespace SystemTextSizeTests
