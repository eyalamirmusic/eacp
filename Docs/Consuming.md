# Using eacp in a project

eacp is meant to be taken as a dependency: a project fetches it with
[CPM](https://github.com/cpm-cmake/CPM.cmake), links the modules it needs and
builds its own apps with the same CMake functions eacp's examples use. This
page is the whole setup, from the fetch to an app and a test target, and how
to turn one of eacp's Gallery demos into an app of the project's own.

## The fetch

A project carries CPM itself (a copy of eacp's `CMake/CPM.cmake`, or CPM's
own download script) and a find module for eacp beside it, `CMake/Findeacp.cmake`:

```cmake
include(CPM)

CPMAddPackage(
        NAME eacp
        GITHUB_REPOSITORY eyalamirmusic/eacp
        GIT_TAG develop
        EXCLUDE_FROM_ALL YES
        OPTIONS
            "EACP_BUILD_WEBVIEW OFF")
```

- `NAME eacp`, lowercase, is the name every consumer uses. CPM keys both
  things that matter on it: `-DCPM_eacp_SOURCE=$HOME/Code/eacp` builds a local
  checkout instead of the fetch (`$HOME`, not `~`, as in "A local Miro source"
  in [Build.md](Build.md)), and a dependency that fetches eacp itself under the
  same name gets this copy rather than a second one. A project that spells it
  `EACP` needs `CPM_EACP_SOURCE` instead, and shares nothing with one that
  spells it `eacp`.
- `EXCLUDE_FROM_ALL YES` builds only the eacp targets the project links (and
  the tools they need), not every library, tool and test eacp defines.
- `GIT_TAG develop` follows eacp's development branch; a tag or a commit hash
  pins it.

The options worth deciding in `OPTIONS` (every one is in [Build.md](Build.md),
"Options"):

- `EACP_BUILD_WEBVIEW` (default `ON`) — off for a project that uses no
  `WebView`: no WKWebView or WebView2 (whose SDK is downloaded at configure
  time on Windows), and no WebKit probe on Linux.
- `EACP_BUILD_GRAPHICS` (default `ON`) — off for a project that needs only the
  portable modules (`Core`, `Network`, the GPU code generator and CPU compute).
- `EACP_UNITY_BUILD` (default `OFF`) — faster cold builds of eacp's libraries,
  at the cost of their per-file `compile_commands.json` entries.

`EACP_ENABLE_TESTS` and `EACP_ENABLE_EXAMPLES` default to whether eacp is the
top-level project, so a consumer builds neither eacp's tests nor its Gallery
without asking.

## The top-level CMakeLists

```cmake
cmake_minimum_required(VERSION 3.31)
project(MyApp VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if (APPLE)
    enable_language(OBJCXX)
    set(CMAKE_XCODE_ATTRIBUTE_CLANG_LINK_OBJC_RUNTIME NO)
endif ()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/CMake")

set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

find_package(eacp REQUIRED)

if (PROJECT_IS_TOP_LEVEL)
    eacp_default_setup()
endif ()

add_subdirectory(Lib)

if (EACP_HAS_TEXT)
    add_subdirectory(App)
endif ()

enable_testing()
add_subdirectory(Tests)
```

- `CMAKE_CXX_SCAN_FOR_MODULES` goes off before eacp is added, so eacp's
  subtree inherits it: nothing in eacp uses C++20 modules, and the scan only
  costs build time.
- `eacp_default_setup()` is what eacp runs for itself when it is the
  top-level project: the Apple deployment targets and iOS signing defaults
  (`CMake/AppleSetup.cmake`), the libc++ transitive-include flag, full LTO in
  Release under Clang and module scanning off. A project that is itself
  fetched by another leaves it to that one.
- The capability variables (`EACP_HAS_DRAW`, `_GPU`, `_TEXT`, `_CONTEXT`,
  `_CAPTURE`, `_VIDEO`, `_WEBVIEW`, `_COREML`, `_THREADS`, `_SOCKETS`,
  `_ALLOCATION_CHECKS`) are published to the cache once eacp has been added, so
  the project gates on them as eacp's own directories do, never on a platform
  test of its own or on
  `if (TARGET ...)` ([Build.md](Build.md), "Capability variables"). Read them
  only after `find_package(eacp)`: before it they hold the previous
  configure's answer.

On Linux, eacp needs the Wayland, X11 and FreeType development packages
([Linux.md](Linux.md)).

## A library

Code worth testing lives in a library both the app and the tests link,
`Lib/CMakeLists.txt`:

```cmake
add_library(my-app-core STATIC Greeting.cpp)
target_include_directories(my-app-core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(my-app-core PUBLIC eacp-core)
set_default_target_setting(my-app-core)
```

Its `Greeting.h` declares `std::string MyApp::greeting(std::string_view name)`,
which the app and the test below call.
`set_default_target_setting` gives the target eacp's warning level and LTO in
Release (and on Apple, for an app, eacp's `Info.plist` template); the
library targets are named `eacp-<module>`: `eacp-core`, `eacp-network`,
`eacp-graphics`, `eacp-gpu`, `eacp-text`, `eacp-ui` and so on, plus
`eacp-test-support` for test executables (below).

## An app

`App/CMakeLists.txt`:

```cmake
eacp_add_app(MyApp Main.cpp
        BUNDLE_ID com.example.myapp
        DISPLAY_NAME "My App"
        DESCRIPTION "One window with a component tree in it.")

target_link_libraries(MyApp PRIVATE my-app-core eacp-ui)
set_target_properties(MyApp PROPERTIES MACOSX_BUNDLE TRUE)

eacp_set_gui_subsystem(MyApp)
set_default_target_setting(MyApp)
```

`eacp_add_app` is the executable (on Android the shared library, on the web
the page) with its bundle identity; [Build.md](Build.md), "App targets", has
the rest of its arguments and the plist and icon functions.
`eacp_set_gui_subsystem` makes it a windowed app on Windows (no console) and
stamps its name, version and `BUNDLE_ID` into the binary; leave it out of a
console tool. On Linux the `BUNDLE_ID` is the windows' Wayland `app_id` and X11
`WM_CLASS`, so name the app's `.desktop` file after it
(`com.example.myapp.desktop`).

`App/Main.cpp` is one view in one window, through
`Graphics::runWindowedApp<View>()`:

```cpp
#include <Greeting.h>

#include <eacp/UI/UI.h>

using namespace eacp;

struct Root final : UI::Component
{
    void paint(UI::Graphics& g) override
    {
        g.fillAll({0.1f, 0.1f, 0.12f, 1.f});
        g.setColour({0.9f, 0.9f, 0.9f, 1.f});
        g.drawText(MyApp::greeting("eacp"),
                   getLocalBounds(),
                   UI::Justification::Centred);
    }
};

int main()
{
    return Graphics::runWindowedApp<UI::HostFor<Root>>(
        {.title = "My App", .width = 480, .height = 320});
}
```

An app with more than one window, a tray icon or other state is a struct
passed to `Apps::run<MyApp>()` instead, constructed once the event loop is up
and destroyed when it ends; a command-line tool is
`Apps::runConsole(argc, argv, body)`, or `Apps::runTool(argc, argv, body)` when
it needs no event loop, which starts faster on macOS.
`Apps::run<MyApp>(argc, argv)` and
`runWindowedApp<View>(argc, argv, ...)` keep the command line for an app that
reads it ([Architecture.md](Architecture.md)).

## Tests

eacp's own tests use [NanoTest](https://github.com/eyalamirmusic/NanoTest),
fetched by `CMake/FindNanoTest.cmake`:

```cmake
include(CPM)

CPMAddPackage(
        NAME NanoTest
        GITHUB_REPOSITORY eyalamirmusic/NanoTest
        GIT_TAG main)
```

`Tests/CMakeLists.txt`:

```cmake
find_package(NanoTest REQUIRED)

set(NANO_TEST_GROUP_BY PREFIX)

nano_add_executable(MyAppTests
        SOURCES GreetingTests.cpp
        TARGETS my-app-core)
```

`nano_add_executable` generates the `main()` and registers every case with
CTest, so `ctest --test-dir build` runs them. A case is named
`Group/whatItChecks`:

```cpp
#include <Greeting.h>

#include <NanoTest/NanoTest.h>

using namespace nano;

auto tGreeting = test("Greeting/namesWhoItGreets") = []
{
    check(MyApp::greeting("eacp") == "Hello, eacp");
};
```

### eacp's test helpers

The checks eacp's own suites share are the `eacp-test-support` target,
header-only under `<eacp/TestSupport/...>` in namespace `eacp::Testing`
(the list: [Toolbox.md](Toolbox.md), "Test checks"). It is defined whenever
eacp is added, builds nothing until a target links it, and depends on no test
framework, so it pulls in no NanoTest. `Gate.h`, `LogCapture.h`, `Stress.h` and
`TestFiles.h` work everywhere; `Pixels.h` and `Nv12.h` need `EACP_HAS_DRAW`, and `GPUReadback.h` and
`GPUBuffers.h` need `EACP_HAS_GPU`, the parts the target links where they
exist:

```cmake
nano_add_executable(MyAppTests
        SOURCES RenderTests.cpp
        TARGETS my-app-core eacp-test-support)
```

```cpp
#include <eacp/TestSupport/GPUReadback.h>

#include <NanoTest/NanoTest.h>

using namespace nano;
using namespace eacp::Testing;

auto tClear = test("Render/clearsToRed") = []
{
    auto image = runBareFrame([](eacp::GPU::Frame& frame)
                              { frame.beginPass({eacp::Graphics::Color::red()}); });

    check(countPixels(image, isRed) == image.width() * image.height());
};
```

## From a Gallery demo to an app

eacp's examples are demos in the one `Gallery` executable
([Build.md](Build.md), "Example gallery"), built with functions
(`Apps/Gallery/Gallery.cmake`) a consumer does not get. Copying one into an
app of its own:

- `EACP_DEMO(<Demo>) { ... }` becomes `int main(int argc, char** argv) { ... }`
  with the same body, and `#include <Gallery/Demo.h>` goes. The rest of the
  source can stay in its `namespace <Demo>Demo`.
- `eacp_add_demo(<Demo> SOURCES ... LINKS ...)` becomes
  `eacp_add_app(<Demo> ...)` with the same sources, `DISPLAY_NAME`,
  `BUNDLE_ID`, `DESCRIPTION`, `ICON`, `ORIENTATION` and `PERMISSIONS`, then
  `target_link_libraries(<Demo> PRIVATE ...)` with what `LINKS` named, then
  `eacp_set_gui_subsystem` (not for a `CONSOLE` demo), `MACOSX_BUNDLE` and
  `set_default_target_setting` as above. `CONSOLE` and `NESTED_PUMP` are
  `eacp_add_app` flags too, read on the web only ([Web.md](Web.md)).
- `SHADERS` becomes `eacp_add_precompiled_shaders(<Demo> SOURCES ...)`
  ([GPU README](../Lib/eacp/GPU/README.md), "Precompiled shaders"), and
  `PLIST` becomes `eacp_add_plist_entries`.
- The capability gate around the call moves to the project's own
  `CMakeLists.txt`, on the same variables.
- What comes from `eacp-gallery` (`Apps/Gallery`) has to be replaced or
  copied: `Gallery::DemoPage`, `HostStatsBar`, `LabelledControl`,
  `runOrSnapshot` (a plain `Graphics::runWindowedApp` in its place),
  `relaunchArguments()` (nothing, outside a gallery) and
  `recordingsDirectory()`.
