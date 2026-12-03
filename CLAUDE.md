# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Git Rules

Claude must never commit or push without explicit permission from the user in
the current conversation.

Claude must never appear in commit metadata: not as author or committer, and
not as a `Co-Authored-By` trailer or a "Generated with Claude" line in the
message. The hooks under `.githooks/` refuse such a commit; activate them once
per clone with `git config core.hooksPath .githooks`.

## Project Overview

eacp is a cross-platform GUI/graphics framework written in modern C++20 with
Objective-C++ interop. It provides abstractions for application lifecycle,
graphics rendering, threading, GPU, and networking, on macOS, iOS, Windows,
Linux (Wayland/X11, Vulkan, FreeType), Android (NativeActivity, Vulkan) and
the web (Emscripten wasm32: a `<canvas>`, WebGPU, FreeType, one thread).

`README.md` is written for users of the library — interface, capabilities and
usage — and stays free of build-system and implementation detail. In-depth
docs live under `Docs/` and beside the modules they describe (see "Where to
read more" below). New implementation-level documentation goes there, not in
the README.

## Platform coverage

Nine capability variables, decided once in the top-level `CMakeLists.txt`, are
what `Lib`, `Apps` and `Tests` read instead of restating the platform test:

- `EACP_HAS_DRAW` → `Graphics` (with `EmbeddedView`), `Tests/Graphics` →
  Apple, Windows, Linux, Android, the web
- `EACP_HAS_GPU` → `GPU`, `GPUWidgets`, `Sprites`, `Apps/GPU`, `Apps/Plugins`
  → same as DRAW
- `EACP_HAS_TEXT` → `Text`, `UI`, `SVG`, `Apps/UI`, `Apps/SVG` → same as DRAW
  (`TEXT` implies `GPU` implies `DRAW`)
- `EACP_HAS_CONTEXT` → the platform 2D tier (`Graphics::Context`, `Font`,
  `TextMetrics`, `TextInput`, retained layers), `Apps/Graphics` → Apple and
  Windows only
- `EACP_HAS_CAPTURE` → `Camera`, `CameraView`, `Video`, `VideoView` → Apple,
  Windows, Android (`Video`/`VideoView` not on iOS or Android)
- `EACP_HAS_WEBVIEW` → the native `WebView` → Apple, Windows, and desktop Linux
  where WebKitGTK 4.1 or WPE WebKit 2.0 is found
- `EACP_HAS_COREML` → `eacp-ml`, `MLTests`, `Apps/ML` → Apple only
- `EACP_HAS_THREADS` → threads a body runs on (code asks
  `Platform::hasThreads()`) → everywhere but the web
- `EACP_HAS_SOCKETS` → eacp's own sockets: HTTP/WebSocket servers, TCP, IPC,
  `eacp-network-json`, the RPC transports (a PUBLIC define on `eacp-network`)
  → everywhere but the web

`Core` and `Network` (its client half on the web, over `fetch()`) build
everywhere, as do the device-free `eacp-gpu-codegen`,
`eacp-cpu-compute`, `eacp-webview-bridge` and `eacp-ml-graph`. The full table,
the dependencies and the CI lanes are in `Docs/Build.md`.

## Build Commands

```bash
# Configure
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF

# Build all targets
cmake --build build

# Build specific target
cmake --build build --target GUI
cmake --build build --target Console
```

Output executables:
- `build/Apps/GUI/GUI.app` (macOS bundle)
- `build/Apps/Console/Console` (command-line app)

### Build Options

Full text of every option: `Docs/Build.md`, "Options".

- `EACP_UNITY_BUILD` (default `OFF`): a unity build collapses the per-file
  entries in `compile_commands.json` that LSP tooling reads, so Claude must
  keep it off, and pass `-DEACP_UNITY_BUILD=OFF` explicitly so a cached `ON` in
  an existing build directory does not survive a reconfigure.
- `EACP_UNITY_BUILD_TESTS` (default `OFF`): unity-builds the tests; Claude
  keeps it off for normal work. But code must stay unity-safe: a unity batch is
  one translation unit, so every file-local name in a test source — anonymous
  namespace helpers, `using` aliases, `t…` registrations — must be unique
  within its target. Shared helpers go in the directory's `Common.h` (or a
  header beside it); a file whose helpers would collide wraps its body in a
  namespace named after it (`namespace MipmapTests`, with an
  `EACP_SHADER_VALUE` outside it naming the type qualified). This holds for
  platform-only sources (`-Linux`, `-Windows`, `-Android`, `-iOS`) too, which
  are unity-built only on their own CI lanes. `-DEACP_UNITY_BUILD_TESTS=ON
  -DCMAKE_UNITY_BUILD_BATCH_SIZE=0` shows every collision at once.
- `EACP_CI_BUILD` (default `OFF`): forces every project's unity flag on to
  reproduce CI exactly. For reproducing CI only, never for LSP-backed work.
- `EACP_PCH` (default `OFF`): one shared STL precompiled header; `<windows.h>`
  is deliberately not in it.
- `EACP_VERBOSE_CONFIGURE` (default `OFF`): prints the finder/probe detail a
  clean configure hides.
- `EACP_BUILD_SPIRV` (default `ON` on Linux only): builds `eacp-spirv`
  (glslang); `ON` on a Mac turns the GLSL compile checks on.
- `EACP_WEBVIEW_DEV` (default `OFF`): webview apps use the Vite dev server
  instead of embedded resources.
- `EACP_HOT_RELOAD` (default `OFF`): dev or static mode for apps wired with
  `eacp_add_hot_reload`; `Docs/HotReload.md` is the whole account.
- `EACP_PRECOMPILE_SHADERS` (default `ON`): build-time shader blobs for apps
  wired with `eacp_add_precompiled_shaders`.
- Web only (`emcmake cmake`, or Emscripten's toolchain file):
  `EACP_WEB_SINGLE_FILE` (default `ON`, wasm embedded in the `.js` so a page
  opens from `file://`), `EACP_WEB_DEFAULT_FONTS` (default `ON`, bundled
  DejaVu), `EACP_WEB_TEST_NODE` and `EACP_WEB_CHROME`; `Docs/Build.md`, "Web".

### Local Miro source

Pass `-DCPM_Miro_SOURCE=$HOME/Code/Miro` (likewise `CPM_ESIMD_SOURCE`) to build
against a local checkout. Use `$HOME`, not `~`: CMake does not expand `~`, and
shell tilde expansion is suppressed inside quotes, so
`-DCPM_Miro_SOURCE="~/Code/Miro"` silently configures against a non-existent
path and fails later with errors like `Unknown CMake command
"miro_add_type_export"`.

## Architecture

New source files are added directly to the module's CMakeLists.txt under the
appropriate `target_sources(...)` call. Platform-specific sources go inside the
matching `APPLE`/`IOS`/`WIN32`/`LINUX` branch, and carry the platform as a
suffix: `Thing-Linux.cpp`, `-Windows`, `-Android`, `-iOS`, `-macOS`, `-Apple`,
`-Posix`, `-Web` (`.mm` for Objective-C++). CMake's `ANDROID` and `EMSCRIPTEN`
are checked before `UNIX`, which both also set.

## Must-know rules

- Read `Docs/Toolbox.md` before writing a helper.
- Public headers use `Threads/Mutex.h` (`Mutex`, `ScopedLock`,
  `ConditionVariable`, …), never `<mutex>` or `<condition_variable>`.
- `Thread` (`Threads/Thread.h`) is the only thread wrapper; new worker threads
  in headers use it, and `launch(body, ThreadOptions)` is the fire-and-forget
  form (`.joinAtShutdown = false` for work that can block indefinitely).
- GPU rendering inside a component tree goes through `UI::GPUComponent`, never
  a native child `GPUView`.
- Give std::function members a non-null default, so call sites never null-check.
- New example apps use `eacp_add_app`; an app is a struct passed to
  `Apps::run<T>()` (or `Graphics::runWindowedApp<MyView>()` for one view).
- Linux: code that means the Vulkan backend and its GLSL asks
  `Platform::isLinuxFamily()`, not `isLinux()` (desktop Linux alone).
- Web: code that needs a thread asks `Platform::hasThreads()` (`Thread`
  refuses to start without one, `launch` and `ThreadPool` fall back to the
  main loop); blocking waits (`runEventLoopFor`, blocking HTTP,
  `OnlineResource::fetch`) exist only in executables linking
  `eacp-core-nested-pump` (`eacp_add_app(... NESTED_PUMP)`).
- `NativeChildSurface` and `Plugins/Reloadable.h` are included directly, never
  through the `Graphics.h`/`Core.h` umbrellas.
- No eacp header may include fmt or miniz; format through `Strings::format`
  (`Utils/Format.h`), zip through `eacp::Zip`.
- Every file-scope name in `Network/WebSocket/` is prefixed
  `webSocket`/`WebSocket` (one unity translation unit).

## Where to read more

- Build options in full, dependencies (CPM, vendored miniz/fmt and how to
  update them, Linux pkg-config groups), capability-variable table, app target
  CMake functions, who owns the process (`isDLL`, `EACP_CLAIM_COPY`), CI lanes
  and the Linux Docker recipe → `Docs/Build.md`
- Core module APIs: app lifecycle, shutdown order, alerts, `View` key routing,
  `GameInput`/gamepads, `EmbeddedView`/`NativeChildSurface`, event loop,
  `callAsync`/`callAfter`/`Timer`, `Thread`/`launch`/`ThreadPool`, Linux loop
  sources and `FdWatcher`, HTTP/WebSocket/`OnlineResource`, processes and
  `BuildRunner`, files, file watchers, zip; plus summaries of `GPUComponent`,
  CPU compute, DXC and ML, and per-platform framework dependencies →
  `Docs/Architecture.md`
- Reusing existing helpers instead of writing new ones → `Docs/Toolbox.md`
- Anything Linux: Wayland/X11 windows, the window-system seam, input/XI2,
  clipboard, menu bar, `EmbeddedView`, root-loop bridge, `NativeChildSurface`
  and XEmbed, gamepads, the Vulkan swapchain, FreeType/Bidi text, the WebKit
  `WebView`, Linux env vars, and running the Weston/Xvfb test suites →
  `Docs/Linux.md`
- Android port (NativeActivity, keys/touch, JNI network, camera and
  permissions, activity lifecycle, Android Studio project) → `Docs/Android.md`,
  with configure options in `Docs/Build.md`, "Android", and the step-by-step
  build/run guide in `Apps/Android/README.md`
- Web target (Emscripten build and `eacp_web_executable`, host pages and
  `web-gallery`, the browser loop and `run()`/`quit()`, the nested pump,
  threadless fallbacks, `fetch()`/`WebSocket` limits, canvas windows and
  input, WebGPU, bundled fonts, the node and headless-Chrome test suites) →
  `Docs/Web.md`, with configure options in `Docs/Build.md`, "Web", the WebGPU
  backend in `Lib/eacp/GPU/README.md`, "The web", and the roadmap in `plan.md`
- GPU module: backends, shaders, precompiled shaders, frame redirect, CPU
  compute semantics, DXC at run time, Vulkan and WebGPU detail →
  `Lib/eacp/GPU/README.md`
- `UI::GPUComponent`, component trees and widgets → `Lib/eacp/UI/README.md`
- ML (`ML::Graph`, Core ML `ML::Model`, cache, design record) →
  `Lib/eacp/ML/README.md`
- Hot reload (`Plugins::Reloadable`, `eacp_add_hot_reload`) →
  `Docs/HotReload.md`
- Export lists (`eacp_add_export_list`) → `Lib/eacp/ExportList/README.md`

## Code Style

Before writing a helper, read `Docs/Toolbox.md`.

Always use the most modern C++ and RAII practices.
Use auto for variables and whenever possible.
Don't use auto for functions and member functions

Don't use comments unless absolutely needed. Use named functions to make code self documenting.

Give std::function members a non-null default — a no-op lambda, or one
returning an empty value (e.g. `[] { return Image {}; }`) — so call sites
invoke them directly without null checks.


Enforced via `.clang-format`:
- Allman brace style
- 85 column limit
- 4-space indentation (no tabs)
- Pointer alignment: left (`int* ptr`)
- Break constructor initializers before comma

Always run clang-format for edited code files
