#include "Demo.h"
#include "ParentConsole.h"
#include "WindowSystem.h"

#include <eacp/Core/App/App.h>
#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <cstdio>
#include <string>

namespace eacp::Gallery
{
namespace
{
struct RunningDemo
{
    std::string_view name;
    bool inGallery = false;
};

RunningDemo& runningDemo()
{
    static auto running = RunningDemo {};
    return running;
}

const Demo* findDemo(Span<const Demo> demos, std::string_view name)
{
    return demos.findIf([name](const Demo& demo)
                        { return Strings::equalsCaseInsensitive(demo.name, name); });
}

void printDemos(std::string_view galleryName, Span<const Demo> demos)
{
    Console::print(Strings::concat(galleryName, ": --demo <name> runs one of"));

    auto width = std::size_t {0};

    for (auto& demo: demos)
        width = std::max(width, demo.name.size());

    for (auto& demo: demos)
    {
        auto padding = std::string(width - demo.name.size() + 2, ' ');
        Console::print(Strings::concat("  ", demo.name, padding, demo.description));
    }
}

// A console demo's printf reaches a pipe, which stdio buffers whole: unbuffered,
// the launcher's console window shows each line as it is printed.
void prepareOutput(const Demo& demo)
{
    if (demo.kind == DemoKind::Console)
        std::setvbuf(stdout, nullptr, _IONBF, 0);
}

// The demo sees argv[0] and whatever followed its name, as its own main() did.
int runWithArguments(const Demo& demo, char* program, Span<char*> rest)
{
    auto arguments = Vector<char*> {program};

    for (auto* argument: rest)
        arguments.add(argument);

    auto count = arguments.size();
    arguments.add(nullptr);

    prepareOutput(demo);
    keepX11Preference(demo.needsX11);
    runningDemo() = {demo.name, true};
    Platform::overrideAppName(demo.name);
    Apps::setCommandLineArgs(count, arguments.data());
    return demo.run(count, arguments.data());
}
} // namespace

int runGallery(std::string_view galleryName,
               Span<const Demo> demos,
               int argc,
               char** argv,
               LauncherMain launcher)
{
    auto arguments = Span<char*> {argv, argc};
    auto first = argc > 1 ? std::string_view {argv[1]} : std::string_view {};

    if (launcher != nullptr && (first.empty() || first.starts_with("--self-test")))
    {
        keepX11Preference(false);
        return launcher(demos, argc, argv);
    }

    useParentConsole();

    if (demos.empty())
    {
        Console::printError(Strings::concat(galleryName, ": no demos built"));
        return 1;
    }

    if (first.empty())
    {
        printDemos(galleryName, demos);
        Console::print(Strings::concat("Running ", demos[0].name));
        return runWithArguments(demos[0], argv[0], {});
    }

    if (first == "--list")
    {
        printDemos(galleryName, demos);
        return 0;
    }

    if (first == "--demo" && argc > 2)
    {
        if (auto* demo = findDemo(demos, argv[2]))
            return runWithArguments(*demo, argv[0], arguments.subspan(3));

        Console::printError(Strings::concat(galleryName, ": no demo ", argv[2]));
    }

    printDemos(galleryName, demos);
    return 1;
}

int runStandalone(const Demo& demo, int argc, char** argv)
{
    prepareOutput(demo);
    runningDemo() = {demo.name, false};
    return demo.run(argc, argv);
}

bool isInGallery()
{
    return runningDemo().inGallery;
}

Vector<std::string> relaunchArguments()
{
    auto& running = runningDemo();

    if (!running.inGallery)
        return {};

    return {"--demo", std::string {running.name}};
}

OwningPointer<Processes::Process> launchSecondInstance()
{
    auto process = OwningPointer<Processes::Process> {};
    auto& arguments = Apps::getAppEnvironment().commandLineArgs;

    if (arguments.size() == 0)
        return process;

    auto options = Processes::ProcessOptions {};
    options.executable = arguments[0];
    options.arguments = relaunchArguments();
    options.captureOutput = false;
    process.create(std::move(options));
    return process;
}

void armAutoQuit(Callback beforeQuit)
{
    auto seconds = Strings::parseOr(getEnvValue("EACP_DEMO_AUTOQUIT_SECONDS"), 0.0);

    if (seconds <= 0.0)
        return;

    auto quit = [beforeQuit]
    {
        beforeQuit();
        Apps::quit();
    };

    Threads::callAfter(Time::MS {(std::int64_t) (seconds * 1000.0)}, quit);
}
} // namespace eacp::Gallery
