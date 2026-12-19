#pragma once

#include "OnlineResourceMonitor.h"

#include <eacp/Graphics/Window/Window.h>
#include <eacp/UI/Host/ComponentHost.h>

namespace eacp::UI
{
class OnlineResourceMonitorHost final : public ComponentHost
{
public:
    OnlineResourceMonitorHost();

    OnlineResourceMonitor& getMonitor();

private:
    OnlineResourceMonitor monitor;
};

class OnlineResourceMonitorWindow
{
public:
    static eacp::Graphics::WindowOptions defaultOptions();

    explicit OnlineResourceMonitorWindow(
        const eacp::Graphics::WindowOptions& options = defaultOptions());

    OnlineResourceMonitor& getMonitor();
    eacp::Graphics::Window& getWindow();

private:
    OnlineResourceMonitorHost host;
    eacp::Graphics::Window window;
};
} // namespace eacp::UI
