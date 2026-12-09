#include "LauncherWindows.h"

#include <eacp/Core/Utils/Strings.h>

namespace eacp::Gallery
{
namespace
{
Graphics::WindowOptions launcherWindowOptions()
{
    auto options = Graphics::WindowOptions {};
    options.title = "eacp Gallery";
    options.width = 860;
    options.height = 540;
    options.minWidth = 640;
    options.minHeight = 400;
    return options;
}

Graphics::WindowOptions consoleWindowOptions(const Demo& demo, bool& closed)
{
    auto options = Graphics::WindowOptions {};
    options.title = Strings::concat(demo.name, " - console");
    options.width = 760;
    options.height = 480;
    options.minWidth = 360;
    options.minHeight = 240;
    options.isPrimary = false;
    options.onQuit = [&closed] { closed = true; };
    return options;
}

template <typename T>
int countRunning(const OwnedVector<T>& items)
{
    auto running = 0;

    for (auto& item: items)
        running += item->isRunning() ? 1 : 0;

    return running;
}
} // namespace

Vector<std::string> demoArguments(const Demo& demo)
{
    return {"--demo", std::string {demo.name}};
}

DemoLaunch consoleLaunch(ConsoleView& view, Vector<std::string> arguments)
{
    auto launch = DemoLaunch {};
    launch.arguments = std::move(arguments);
    launch.captureOutput = true;
    launch.onOutput = [&view](std::string_view chunk) { view.append(chunk); };
    launch.onExit = [&view](int exitCode) { view.showExit(exitCode); };
    return launch;
}

LauncherHost::LauncherHost(Span<const Demo> demos)
    : view(demos)
{
    setFontPointSize(13.f);
    setRootComponent(view);
}

ConsoleHost::ConsoleHost(std::string demoName)
    : view(std::move(demoName))
{
    setFontPointSize(13.f);
    setRootComponent(view);
}

ConsoleWindow::ConsoleWindow(const Demo& demo)
    : host(std::string {demo.name})
    , window(host, consoleWindowOptions(demo, closed))
    , process(consoleLaunch(host.view, demoArguments(demo)))
{
    host.view.onStop = [this] { process.stop(); };

    if (!process.launched())
        host.view.showLaunchFailure();
}

void ConsoleWindow::poll()
{
    process.poll();
}

bool ConsoleWindow::isRunning() const
{
    return process.isRunning();
}

bool ConsoleWindow::isClosed() const
{
    return closed;
}

const ConsoleView& ConsoleWindow::getView() const
{
    return host.view;
}

LauncherApp::LauncherApp(Span<const Demo> demos)
    : host(demos)
    , window(host, launcherWindowOptions())
{
    host.view.onLaunch = [this](const Demo& demo) { launch(demo); };
    updateStatus();
}

LauncherView& LauncherApp::getView()
{
    return host.view;
}

const OwnedVector<ConsoleWindow>& LauncherApp::getConsoles() const
{
    return consoles;
}

void LauncherApp::launch(const Demo& demo)
{
    if (demo.kind == DemoKind::Console)
    {
        consoles.createNew(demo);
        lastLaunch = Strings::concat("Started ", demo.name, ".");
    }
    else
    {
        auto launch = DemoLaunch {};
        launch.arguments = demoArguments(demo);

        auto& process = windowed.createNew(std::move(launch));
        lastLaunch = process.launched()
                         ? Strings::concat("Started ", demo.name, ".")
                         : Strings::concat("Could not start ", demo.name, ".");
    }

    updateStatus();
}

void LauncherApp::poll()
{
    for (auto& console: consoles)
        console->poll();

    for (auto& process: windowed)
        process->poll();

    consoles.eraseIf([](auto& console) { return console->isClosed(); });
    windowed.eraseIf([](auto& process) { return !process->isRunning(); });
    updateStatus();
}

void LauncherApp::updateStatus()
{
    auto running = countRunning(windowed) + countRunning(consoles);
    auto text = running == 0
                    ? lastLaunch
                    : Strings::concat(lastLaunch, "  ", running, " running.");

    if (text != host.view.getStatus())
        host.view.setStatus(std::move(text));
}
} // namespace eacp::Gallery
