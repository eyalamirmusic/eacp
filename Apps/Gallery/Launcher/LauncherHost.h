#pragma once

#include "LauncherView.h"

#include <eacp/Graphics/Window/Window.h>
#include <eacp/UI/Host/ComponentHost.h>

namespace eacp::Gallery
{
Graphics::WindowOptions launcherWindowOptions();

struct LauncherHost final : UI::ComponentHost
{
    explicit LauncherHost(Span<const Demo> demos);

    LauncherView view;
};
} // namespace eacp::Gallery
