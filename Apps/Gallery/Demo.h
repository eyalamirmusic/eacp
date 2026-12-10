#pragma once

#include <eacp/Core/Process/Process.h>
#include <eacp/Core/Utils/Common.h>
#include <eacp/Core/Utils/Containers.h>

#include <string>
#include <string_view>

// One demo of the example gallery: what eacp_add_demo (Apps/Gallery/Gallery.cmake)
// lists, and what a demo source defines in place of main():
//
//   namespace TriangleDemo
//   {
//   struct TriangleView final : GPU::GPUView { ... };
//   }
//
//   EACP_DEMO(Triangle)
//   {
//       return Graphics::runWindowedApp<TriangleView>();
//   }
//
// The body is the old main()'s, argc and argv included, and its names resolve
// in the demo's own namespace, <Name>Demo, which keeps every demo apart from
// the others in one executable.

namespace eacp::Gallery
{
using DemoMain = int (*)(int argc, char** argv);

// What a demo opens: a window of its own, or nothing, printing as it goes
// (eacp_add_demo's CONSOLE).
enum class DemoKind
{
    Window,
    Console
};

struct Demo
{
    std::string_view name;
    std::string_view description;

    // The module that declared it (Apps/<Module>), which the launcher groups by.
    std::string_view module;
    DemoKind kind = DemoKind::Window;
    DemoMain run = nullptr;

    // Keeps the X11 preference a module it links asks for on Linux
    // (eacp_add_demo's X11); every other gallery process withdraws it.
    bool needsX11 = false;
};

// The gallery's launcher window, opened when it is started with no argument.
// It also takes `--self-test` and the hidden modes that test drives.
using LauncherMain = int (*)(Span<const Demo> demos, int argc, char** argv);

// The gallery's main(): `--demo <name>` runs that demo with the arguments after
// it and `--list` prints the demos. With neither, the launcher opens where there
// is one; where there is none, the list is printed and the first demo runs. A
// demo run so takes its own name as the app's (Platform::overrideAppName), so
// its app folders and WebView2 data are its own, as when it was built alone.
int runGallery(std::string_view galleryName,
               Span<const Demo> demos,
               int argc,
               char** argv,
               LauncherMain launcher = nullptr);

// The main() of a demo built as an app of its own, on Android and iOS.
int runStandalone(const Demo& demo, int argc, char** argv);

// Whether the running demo was picked from a gallery rather than built alone.
bool isInGallery();

// What a demo that starts its own executable again (Files::executablePath() or
// argv[0]) passes first so the child runs it rather than the launcher:
// {"--demo", <name>} in a gallery, nothing standalone.
Vector<std::string> relaunchArguments();

// Starts this executable again running the same demo (relaunchArguments()),
// its output left on the console, for a demo whose second process plays the
// other role. Null when the command line gives no executable.
OwningPointer<Processes::Process> launchSecondInstance();

// Quits the app once EACP_DEMO_AUTOQUIT_SECONDS has passed, calling beforeQuit
// first; does nothing when the variable is unset or not a positive number.
// Time-driven, so it fires whether or not anything renders.
void armAutoQuit(Callback beforeQuit = [] {});
} // namespace eacp::Gallery

#define EACP_DEMO(Name)                                                          \
    namespace Name##Demo                                                         \
    {                                                                            \
    int runDemo(int argc, char** argv);                                          \
    }                                                                            \
    int Name##Demo::runDemo([[maybe_unused]] int argc,                           \
                            [[maybe_unused]] char** argv)
