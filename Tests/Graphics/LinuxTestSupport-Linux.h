#pragma once

#include "Common.h"

#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Graphics/View/View-Linux.h>

#include <optional>
#include <source_location>
#include <string>
#include <string_view>

// What the Linux window suites (X11, Wayland, EmbeddedView, NativeChildSurface)
// share whatever window system they drive.

namespace eacp::Graphics
{
// The one case in each suite that does not self-skip: every other case skips
// without a display, and would report a pass with none at all.
inline void checkDisplayPresentWhenRequired(
    bool reachable,
    std::string_view server,
    const char* displayVariable,
    const std::source_location& location = std::source_location::current())
{
    LOG(server,
        ": ",
        reachable ? getEnvValue(displayVariable) : std::string {"none reached"});

    if (!getEnvFlag("EACP_REQUIRE_DISPLAY"))
        return;

    nano::check(reachable,
                "EACP_REQUIRE_DISPLAY=1 but no " + std::string {server}
                    + " was reached - every other case in this binary would "
                      "have skipped and reported a pass",
                location);
}

// The output size Scripts/with-xvfb and Scripts/with-weston publish as
// "<width>x<height>", and nothing a real desktop session sets.
inline std::optional<Point> outputSizeFrom(const char* variable)
{
    const auto parts = Strings::split(getEnvValue(variable), 'x');

    if (parts.size() != 2)
        return {};

    const auto width = Strings::tryParseFloat(parts[0]);
    const auto height = Strings::tryParseFloat(parts[1]);

    if (!width || !height)
        return {};

    return Point {*width, *height};
}

// check() reports and carries on, which is what a suite wants - but a case
// that then reads the event it has just failed to find would take the process
// down with it instead of failing.
inline bool checkArrived(
    bool condition,
    std::string_view message = {},
    const std::source_location& location = std::source_location::current())
{
    nano::check(condition, message, location);

    return condition;
}

// What a GPUView is to the window backend: a view with a native surface of its
// own under it, counting what the backend tells it about that surface.
template <typename Base = View>
struct PresentingViewOf : Base
{
    PresentingViewOf()
        : record(requestViewSurface(*this))
    {
        record.onAvailable = [this] { ++available; };
        record.onLost = [this] { ++lost; };
        record.onResized = [this] { ++resized; };
        record.onFrameDone = [this] { ++frames; };
    }

    ~PresentingViewOf() override
    {
        // ~View fires onLost when this object's own members are already gone.
        record.onAvailable = [] {};
        record.onLost = [] {};
        record.onResized = [] {};
        record.onFrameDone = [] {};
    }

    bool hasSurface() const { return record.handle.isValid(); }

    ViewSurface& record;
    int available = 0;
    int lost = 0;
    int resized = 0;
    int frames = 0;
};
} // namespace eacp::Graphics
