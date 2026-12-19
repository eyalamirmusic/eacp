#include "Display.h"

#include "LinuxWindowSystem-Linux.h"

namespace eacp::Graphics
{
namespace
{
Display linuxFallbackDisplay()
{
    const auto frame = Rect {0.f, 0.f, 1280.f, 800.f};

    return {frame, frame, 1.f};
}
} // namespace

Display primaryDisplay()
{
    auto output = linuxPrimaryOutput();

    if (!output)
        return linuxFallbackDisplay();

    return {output->frame, output->frame, output->scale};
}

bool primaryPointerIsTouch()
{
    return false;
}
} // namespace eacp::Graphics
