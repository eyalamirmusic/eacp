#include "LauncherHost.h"

namespace eacp::Gallery
{
Graphics::WindowOptions launcherWindowOptions()
{
    return {.title = "eacp Gallery",
            .width = 860,
            .height = 540,
            .minWidth = 640,
            .minHeight = 400};
}

LauncherHost::LauncherHost(Span<const Demo> demos)
    : view(demos)
{
    setFontPointSize(13.f);
    setRootComponent(view);
}
} // namespace eacp::Gallery
