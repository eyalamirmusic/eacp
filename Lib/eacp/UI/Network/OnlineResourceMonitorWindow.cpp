#include "OnlineResourceMonitorWindow.h"

namespace eacp::UI
{
OnlineResourceMonitorHost::OnlineResourceMonitorHost()
{
    setFontPointSize(13.f);
    setRootComponent(monitor);
}

eacp::Graphics::WindowOptions OnlineResourceMonitorWindow::defaultOptions()
{
    return {.title = "Online resources",
            .width = 820,
            .height = 560,
            .minWidth = 520,
            .minHeight = 320};
}

OnlineResourceMonitorWindow::OnlineResourceMonitorWindow(
    const eacp::Graphics::WindowOptions& options)
    : window(host, options)
{
}

OnlineResourceMonitor& OnlineResourceMonitorHost::getMonitor()
{
    return monitor;
}

OnlineResourceMonitor& OnlineResourceMonitorWindow::getMonitor()
{
    return host.getMonitor();
}

eacp::Graphics::Window& OnlineResourceMonitorWindow::getWindow()
{
    return window;
}
} // namespace eacp::UI
