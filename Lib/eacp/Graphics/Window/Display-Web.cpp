#include "Display.h"

#include "WebWindowSystem-Web.h"

#include <array>

namespace eacp::Graphics
{
namespace
{
Display webFallbackDisplay()
{
    const auto frame = Rect {0.f, 0.f, 1280.f, 800.f};

    return {frame, frame, 1.f};
}
} // namespace

Display primaryDisplay()
{
    auto metrics = std::array<double, 4> {};
    eacp_web_screen_metrics(metrics.data());

    if (metrics[0] <= 0.0 || metrics[1] <= 0.0)
        return webFallbackDisplay();

    auto frame = Rect {0.f, 0.f, (float) metrics[0], (float) metrics[1]};
    auto workArea = frame;

    if (metrics[2] > 0.0 && metrics[3] > 0.0)
        workArea = {0.f, 0.f, (float) metrics[2], (float) metrics[3]};

    return {frame, workArea, webDevicePixelRatio()};
}

bool primaryPointerIsTouch()
{
    return eacp_web_primary_pointer_is_coarse() != 0;
}
} // namespace eacp::Graphics
