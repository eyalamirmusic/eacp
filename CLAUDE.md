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

`Lib`, `Apps` and `Tests` gate on the capability variables `EACP_HAS_DRAW`,
`_GPU`, `_TEXT`, `_CONTEXT`, `_CAPTURE`, `_VIDEO`, `_WEBVIEW`, `_COREML`,
`_THREADS`, `_SOCKETS` and `_ALLOCATION_CHECKS` (set once in the top-level
`CMakeLists.txt`), never on a platform test of their own; `_THREADS` and
`_SOCKETS` are off only on the web. Which platform has which, and what builds
everywhere: `Docs/Build.md`, "Capability variables".

## Build Commands

```bash
# Configure
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF

# Build all targets
cmake --build build

# Build specific target
cmake --build build --target Gallery
cmake --build build --target eacp-ui
```

Nearly every example is a demo in one executable, `build/Apps/Gallery/Gallery`
(`Gallery.app/Contents/MacOS/Gallery` on macOS, `Gallery.exe` on Windows):
run it alone for the launcher, `Gallery --list` to name the demos,
`Gallery --demo GUI` or `Gallery --demo Console` to run one.

### Build Options

Every option in full: `Docs/Build.md`, "Options". The ones Claude acts on:

- Keep `EACP_UNITY_BUILD` off, and pass `-DEACP_UNITY_BUILD=OFF` explicitly so
  a cached `ON` does not survive a reconfigure: a unity build collapses the
  per-file `compile_commands.json` entries LSP tooling reads.
- Keep `EACP_UNITY_BUILD_TESTS` off, but write unity-safe tests: a batch is one
  translation unit, so every file-local name in a test source (anonymous
  namespace helpers, `using` aliases, `t…` registrations) must be unique within
  its target. Shared helpers go in the directory's `Common.h` (or a header
  beside it), or in `Lib/eacp/TestSupport` (`eacp-test-support`) when more
  than one suite, or a consumer's tests, would use them; a file whose helpers would collide wraps its body in a namespace
  named after it (`namespace MipmapTests`, with an `EACP_SHADER_VALUE` outside
  it naming the type qualified). This holds for platform-only sources
  (`-Linux`, `-Windows`, `-Android`, `-iOS`) too, unity-built only on their own
  CI lanes. `-DEACP_UNITY_BUILD_TESTS=ON -DCMAKE_UNITY_BUILD_BATCH_SIZE=0`
  shows every collision at once.
- `EACP_CI_BUILD` turns all unity flags on: for reproducing CI only, never for
  LSP-backed work.
- Web builds (`emcmake cmake`) have options of their own: `Docs/Build.md`,
  "Web".

A local Miro or ESIMD checkout (`-DCPM_<Name>_SOURCE=$HOME/...`, `$HOME` not
`~`): `Docs/Build.md`, "A local Miro source" (ESIMD's flag is under
"Dependencies").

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
- Give std::function members a non-null default — a no-op lambda, or one
  returning an empty value (e.g. `[] { return Image {}; }`) — so call sites
  invoke them directly without null checks.
- An app is a struct passed to `Apps::run<T>()` (or
  `Graphics::runWindowedApp<MyView>()` for one view). Every new example is a
  demo, `eacp_add_demo(<Demo> SOURCES … [CONSOLE] [NESTED_PUMP]
  [WEB_THREADS])` in its module's CMakeLists, which puts it in the one
  `Gallery` executable, under that module in its launcher (`eacp_add_app`
  only for the few that cannot share a process, e.g. hot reload or
  `Apps/Web`; `WEB_THREADS` adds a `THREADS` `<Demo>Threads` app on the web,
  whose Gallery is one-thread); its
  source defines `EACP_DEMO(<Demo>)` in place of `main()` with everything else
  in `namespace <Demo>Demo` (`Docs/Build.md`, "Example gallery"); code two or
  more demos repeat goes in `eacp-gallery` (`Apps/Gallery`), which only demo
  targets link.
- Linux: code that means the Vulkan backend and its GLSL asks
  `Platform::isLinuxFamily()`, not `isLinux()` (desktop Linux alone).
- Web: code that needs a thread asks `Platform::hasThreads()`, a run-time
  check: true only in executables linked `THREADS` (`eacp_add_app`/
  `eacp_web_executable`), else `Thread` refuses to start and `launch` and
  `ThreadPool` fall back to the main loop. A `THREADS` app sizes its pool to
  `EACP_WEB_PTHREAD_POOL_SIZE` and never blocks the browser's main thread;
  blocking waits (`runEventLoopFor`, blocking HTTP,
  `OnlineResource::fetch`) exist only in executables linking
  `eacp-core-nested-pump` (`NESTED_PUMP` on `eacp_add_demo`/`eacp_add_app`).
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
- Using eacp from another project (the CPM fetch as `NAME eacp`, options,
  `eacp_default_setup()`, app and NanoTest templates, the `eacp-test-support`
  helpers, a Gallery demo turned into an app) → `Docs/Consuming.md`
- Core module APIs: app lifecycle, shutdown order, alerts, `View` key routing,
  `GameInput`/gamepads, `EmbeddedView`/`NativeChildSurface`, event loop,
  `callAsync`/`callAfter`/`Timer`, `Thread`/`launch`/`ThreadPool`,
  `RealtimeHandOff`, Linux loop sources and `FdWatcher`,
  HTTP/WebSocket/`OnlineResource`, processes and `BuildRunner`, files, file
  watchers, zip; plus summaries of `GPUComponent`,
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
  `Docs/Web.md` (its open items and roadmap under "Not there yet"), with
  configure options in `Docs/Build.md`, "Web", and the WebGPU backend in
  `Lib/eacp/GPU/README.md`, "The web"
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

Always use the most modern C++ and RAII practices.
Use auto for variables whenever possible, but not for functions and member
functions.

Comments are the exception: name things instead. Read `Docs/Comments.md`
before writing or editing comments.

Enforced via `.clang-format`:
- Allman brace style
- 85 column limit
- 4-space indentation (no tabs)
- Pointer alignment: left (`int* ptr`)
- Break constructor initializers before comma

Always run clang-format for edited code files
