#pragma once

#include "ConsoleView.h"
#include "DemoProcess.h"
#include "LauncherView.h"

#include <eacp/Core/Threads/Timer.h>
#include <eacp/Graphics/Window/Window.h>
#include <eacp/UI/Host/ComponentHost.h>

namespace eacp::Gallery
{
// The arguments that make the gallery run `demo` in a child.
Vector<std::string> demoArguments(const Demo& demo);

// A launch whose output and exit `view` shows.
DemoLaunch consoleLaunch(ConsoleView& view, Vector<std::string> arguments);

struct LauncherHost final : UI::ComponentHost
{
    explicit LauncherHost(Span<const Demo> demos);

    LauncherView view;
};

struct ConsoleHost final : UI::ComponentHost
{
    explicit ConsoleHost(std::string demoName);

    ConsoleView view;
};

// A console demo running in a child, its output in a window of its own. Closing
// the window ends the child if it is still running, once the launcher next
// polls.
class ConsoleWindow
{
public:
    explicit ConsoleWindow(const Demo& demo);

    void poll();
    bool isRunning() const;
    bool isClosed() const;
    const ConsoleView& getView() const;

private:
    bool closed = false;
    ConsoleHost host;
    Graphics::Window window;
    DemoProcess process;
};

// The launcher window and every demo started from it. Quitting it ends every
// child still running, windowed demos included, so none is left behind.
class LauncherApp
{
public:
    explicit LauncherApp(Span<const Demo> demos);

    LauncherView& getView();
    const OwnedVector<ConsoleWindow>& getConsoles() const;

private:
    void launch(const Demo& demo);
    void poll();
    void updateStatus();

    LauncherHost host;
    Graphics::Window window;
    OwnedVector<ConsoleWindow> consoles;
    OwnedVector<DemoProcess> windowed;
    std::string lastLaunch;
    Threads::Timer pollTimer {[this] { poll(); }, 20};
};
} // namespace eacp::Gallery
