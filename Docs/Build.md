# Building

eacp uses CMake (3.31+) and a C++20 toolchain. The top-level `README.md` has
the two commands a build needs; this page is everything behind them: the
dependencies, every option, the capability variables that decide which
modules a platform gets, the pieces that build everywhere, and how CI runs.

After cloning, run `git config core.hooksPath .githooks` once. It turns on
the repository's two hooks: `pre-commit` refuses a commit whose author or
committer names Claude or Anthropic, and `commit-msg` refuses a message with a
`Co-Authored-By` trailer for either, an `@anthropic.com` address or a
"Generated with Claude" line.

## Dependencies

Dependencies are fetched by [CPM](https://github.com/cpm-cmake/CPM.cmake) at
configure time — `ea_data_structures`, `Miro`, `ResEmbed`,
[`ESIMD`](https://github.com/eyalamirmusic/ESIMD) (the SIMD kernels behind
`Graphics`' image operations, the camera frame conversion and `Core`'s UTF-8
validation, namespace
`esimd`, `<ESIMD/ESIMD.h>`, a library of its own so other projects can take it
without eacp — it was `Lib/eacp/SIMD` until it became a repo of its own, and
its tests live there; `CMake/FindESIMD.cmake`, the
`ESIMD` target, `-DCPM_ESIMD_SOURCE=$HOME/Code/ESIMD` for a local checkout),
`stb` (`CMake/FindStb.cmake`, the header-only `eacp-stb` target: the PNG/JPEG
codec on Linux and the web, and the raw-data decode everywhere, compiled once
in `Image/ImageStb.cpp` with its symbols kept internal) and,
behind `EACP_BUILD_SPIRV` and so on Linux only by default, `glslang`. With
`EACP_ENABLE_TESTS` on, `NanoTest` (`CMake/FindNanoTest.cmake`) is fetched too,
and where `EACP_HAS_ALLOCATION_CHECKS` is on,
[`ScopedMemoryAllocations`](https://github.com/eyalamirmusic/ScopedMemoryAllocations)
(`CMake/FindScopedMemoryAllocations.cmake`, the `AllocationsChecker` target,
`-DCPM_ScopedMemoryAllocations_SOURCE=$HOME/Code/ScopedMemoryAllocations` for a
local checkout): it replaces `malloc`, `free` and `operator new` in the
executable that links it, to catch an allocation on a thread that may not make
one, so only `RealtimeTests` does. The suite's `AllocationProbe` reports two
numbers: `count`, every allocation and free the checker caught on the thread,
and `ownCount`, the part with nothing but the executable, the C++ runtime and
the system allocator on the stack inside the probe's scope. How much `count`
holds of what macOS's system frameworks allocate depends on the library's
version: all of it from the version that observes libmalloc, only C++ `new` and
`delete` before that. On Linux the executable's `malloc` serves the shared
libraries too, so `count` holds theirs with either.
`EACP_REALTIME_TRACE=1` prints the stack of each distinct allocation the checker
caught and whether it was the executable's own. A Linux build
adds `Vulkan-Headers`, `volk` and `VulkanMemoryAllocator`
(`CMake/FindVulkanBackend.cmake`, one `eacp-vulkan` target, fetched on no
other platform), libcurl for the
HTTP client, and three pkg-config groups, none of them optional on Linux,
found against the machine's own libraries: the Wayland client library,
`wayland-protocols` with `wayland-scanner`, xkbcommon and libdecor
(`CMake/FindWayland.cmake`, one `eacp-wayland` target holding the generated
protocol code); xcb with `xcb-xkb`, `xkbcommon-x11`,
`xcb-randr`, `xcb-xfixes`, `xcb-cursor`, `xcb-icccm` and `xcb-xinput` for the
X11 backend (`CMake/FindX11Backend.cmake`, one `eacp-x11` target; no Xlib
symbol anywhere); and FreeType, HarfBuzz and
fontconfig for the glyph rasterizer (`CMake/FindLinuxText.cmake`, one
`eacp-linux-text` target). One optional group beside them, for the `WebView`,
left out with a `STATUS` line where it is missing: WebKitGTK 4.1
(`webkit2gtk-4.1` 2.40+, `libwebkit2gtk-4.1-dev` on Debian/Ubuntu and in the
`Dockerfile`; `CMake/FindWebKitGTK.cmake`, one `eacp-webkitgtk` target that
only `eacp-webkit-helper` and its engine link, so GTK enters no eacp library or
app) or WPE WebKit 2.0 (`wpe-webkit-2.0` 2.50+ and `wpe-platform-2.0`,
`libwpewebkit-2.0-dev` on Debian; `CMake/FindWPE.cmake`, one `eacp-wpe` target
that `eacp-webview` links PRIVATE on that backend); `Dockerfile.webview` is a
Debian image with WPE, which Ubuntu does not ship. Nothing
links `libvulkan`: `volkInitialize()` opens it by name at runtime, so a
machine with no driver builds the same binary and reports `Device::isValid()`
false. The package names are in [Linux.md](Linux.md). Where `EACP_HAS_VIDEO` is
on, a Linux build also fetches
[`vo-aacenc`](https://github.com/mstorsjo/vo-aacenc) (0.1.3,
Apache-2.0, copyright 2003-2010 VisualOn, `CMake/FindVoAacEnc.cmake`): its
portable C sources alone, compiled as the static `eacp-vo-aacenc` target with
its warnings silenced and its symbols hidden, which `eacp-video` links PRIVATE.
Its license and notice travel with an app that links it
([Linux.md](Linux.md), "AAC encoding"). An Android build
fetches nothing more and needs no libcurl: its HTTP and WebSocket clients are
Java's own, reached through JNI. A web build fetches nothing more either and
links nothing of the system's: its HTTP and WebSocket clients are the
runtime's `fetch()` and `WebSocket`, reached through two JS libraries
`eacp-network` adds to every link, and its WebGPU, FreeType and HarfBuzz are
Emscripten's own ports (`emdawnwebgpu`, `freetype`, `harfbuzz`, and the
`zlib` FreeType pulls in), which Emscripten downloads into its cache on first
use. It needs Emscripten and
node on the machine (see [Web.md](Web.md)).

Three dependencies are carried in the tree instead. One is `ThirdParty/miniz`,
the amalgamated miniz 3.1.2 pair beside its MIT license, built as its own C
target so it never joins a unity build and its warnings are silenced. Only
`eacp-core` links it, PRIVATE, and only `Utils/Zip.cpp` includes its header,
so the whole of it is reached through `eacp::Zip`. To update it, replace the
files under `ThirdParty/miniz` and the version in its README.

Another, `ThirdParty/fmt`, is carried the same way: fmt 12.2.0's
`include/fmt` headers and `src/format.cc` alone, unmodified, beside its MIT
license, built as its own static C++ target with its warnings silenced. Only
`eacp-core` links it, PRIVATE, so no eacp header may include it, and only
`Utils/Format.cpp` does, behind `eacp::Strings::format` (`Utils/Format.h`, a
type-erased bridge every module — and `LOGF` — formats through). fmt's `base.h`
requires `/utf-8` on MSVC of every translation unit that includes it, so the
fmt target sets the flag PRIVATE on its own `format.cc` and `eacp-core` sets it
on `Format.cpp` alone. To update it, replace those files and the version in
its README.

The third, `ThirdParty/openh264`, is headers alone: the four public ones of
[OpenH264](https://github.com/cisco/openh264) 2.7.0, unmodified, beside its
BSD-2-Clause license. The header-only `eacp-openh264` target exists only on
desktop Linux with `EACP_HAS_VIDEO` on, where `eacp-video` links it PRIVATE.
None of the library is built or linked: `libopenh264.so.8` is opened by name at
runtime ([Linux.md](Linux.md), "H.264 encoding and decoding"). To update it,
replace the headers and the license and change the version in its README.

One more is data rather than code: `ThirdParty/DejaVu`, DejaVu Sans and DejaVu
Sans Mono 2.37 (regular and bold, unmodified, beside their license), which the
web build embeds into `eacp-text` as its default fonts while
`EACP_WEB_DEFAULT_FONTS` is on ([Web.md](Web.md), "Text"). No other platform
builds them in. To update them, replace the four files and the license and
change the version in its README.

## Options

- `EACP_UNITY_BUILD` (default `OFF`) — compiles eacp libraries as CMake unity
  builds, which is markedly faster for a cold full-project build. It is off by
  default because a unity build collapses per-file entries in
  `compile_commands.json`, which is what language servers read. Pass
  `-DEACP_UNITY_BUILD=OFF` explicitly when reconfiguring a build directory
  that may have cached `ON`.

- `EACP_UNITY_BUILD_TESTS` (default `OFF`) — compiles the test executables
  under `Tests/` as unity builds. The tests are many small sources that each
  parse the same headers, so this is where unity pays most: a clean build of
  the tests dropped from 253 s to 76 s of CPU time when measured, about 2.4
  times faster on the wall clock, while an incremental edit to one test source
  costs 0.4 s more. It is off by default for the same `compile_commands.json`
  reason as `EACP_UNITY_BUILD`, and `EACP_CI_BUILD` forces it on.

  A unity batch is one translation unit, so every file-local name in a test
  source — the helpers in its anonymous namespace, its `using` aliases and its
  `t…` registrations — must be unique within its target, not just within its
  file. Helpers several sources share live in the directory's `Common.h` or a
  header beside it; a source whose own helpers would collide wraps its body in
  a namespace named after the file (`namespace MipmapTests { ... }`), with any
  `EACP_SHADER_VALUE` closing the namespace around it and naming the type
  qualified. The platform-only sources (`-Linux`, `-Windows`, `-Android`,
  `-iOS`) are unity-built only on their own lanes, so a collision there shows
  up in CI rather than locally. A batch size of 0 puts each target in a single
  translation unit and shows every collision at once:

  ```bash
  cmake -G Ninja -B build-unity -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
        -DEACP_UNITY_BUILD_TESTS=ON -DCMAKE_UNITY_BUILD_BATCH_SIZE=0
  ```

  The example gallery (below, "Example gallery") follows
  `EACP_UNITY_BUILD`, not this, and its demos keep the same rule: each demo
  source's body is in a namespace of its own, `<Demo>Demo`.

- `EACP_BUILD_GRAPHICS` (default `ON`) — builds the whole drawing half. Turn it
  off to build only the portable modules, on any platform. It is the only
  switch that leaves the Linux backend out; there is no Linux-specific one.

- `EACP_BUILD_WEBVIEW` (default `ON`) — builds the native `WebView` module
  where the platform has one. On Linux that is a WebKit found by pkg-config:
  WebKitGTK 4.1 (`CMake/FindWebKitGTK.cmake`, `webkit2gtk-4.1` 2.40 or later;
  `libwebkit2gtk-4.1-dev` on Debian/Ubuntu, `webkit2gtk4.1-devel` on Fedora)
  or WPE WebKit 2.0 (`CMake/FindWPE.cmake`, `wpe-webkit-2.0` 2.50 or later and
  `wpe-platform-2.0`; `libwpewebkit-2.0-dev`, Debian only). Where neither is
  found the module is left out with a `STATUS` line rather than failing the
  configure.

- `EACP_LINUX_WEBVIEW_BACKEND` (default `auto`) — which of the two the Linux
  `WebView` runs on: `gtk` (WebKitGTK 4.1 in the `eacp-webkit-helper`
  process, embedded over XEmbed into an X11 window), `wpe` (WPE WebKit in
  process, presented through a child `GPUView`), or `auto`, which takes `gtk`
  where `webkit2gtk-4.1` is found and `wpe` otherwise. The choice is the
  `EACP_LINUX_WEBVIEW` variable and a `STATUS` line. Wherever WebKitGTK is
  installed the helper and the GTK engine are built, whichever backend
  `eacp-webview` uses, unless `EACP_BUILD_WEBVIEW` is off; the engine
  protocol (`eacp-webkit-protocol`) is built on every Linux build.
  [Linux.md](Linux.md), "WebView", is the account.

- `EACP_REQUIRE_WEBVIEW` (default `OFF`) — makes a missing web runtime fatal
  instead, for a build that must have the WebView. Only Linux can miss one.
  The `Dockerfile` (Ubuntu 24.04) has WebKitGTK 4.1 installed;
  `Dockerfile.webview` is a Debian image with WPE WebKit, the place to build
  and test the WPE backend (Ubuntu ships no WPE WebKit 2.0).

- The Vite demos under `Apps/WebView` (`WebViewEmbed`,
  `WebViewReactAnim`, `WebViewTodo`, `WebViewSubApi`, `WebViewSubApiReact`,
  `WebViewToggle`) build their pages with node, and are added only where
  `node` is on the `PATH`; without it configure skips them with a `STATUS`
  line. `WebViewToggle` also needs `EACP_HAS_CONTEXT`, since its toolbar is
  drawn through a `Context`, so Linux leaves it out. Each is two calls:
  `eacp_add_webview_app(<Demo> LIBRARY_ONLY APP_HEADER ...)` builds
  `<Demo>_app` (schema codegen, Vite build, embedded page) and no executable,
  and `eacp_add_demo(<Demo> ... LINKS <Demo>_app)` puts it in the gallery
  (below, "Example gallery"); the app's tests link `<Demo>_app` too.

- `EACP_CI_BUILD` (default `OFF`) — the single switch that reproduces CI's
  exact configuration locally. It forces `EACP_UNITY_BUILD`,
  `EACP_UNITY_BUILD_TESTS`, `MIRO_UNITY_BUILD` and `ESIMD_UNITY_BUILD` on.
  Because it turns unity on, it is for reproducing CI, not for LSP-backed
  development.

  ```bash
  cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo -DEACP_CI_BUILD=ON
  ```

- `EACP_PCH` (default `OFF`) — shares one precompiled header, the STL,
  across every eacp target, which is worth roughly a third of the compile
  time of a typical translation unit. It holds no eacp header on purpose, but
  editing `CMake/Pch.h` still rebuilds the project, so it is off for normal
  work; CI leaves it off too, since its compiler cache (below) cannot cache
  MSVC's precompiled headers and a cache hit saves the whole compile where the
  image saved a third. `<windows.h>` is deliberately not in it: CMake builds a PCH
  with `/FI`, so the payload is force-included into every translation unit,
  and windows.h brings two dozen macros with it — `near` and `far` among them,
  which are lowercase and so collide with ordinary member names. Measured, it
  saves a portable TU nothing (475 ms against an STL-only image, 478 ms with
  windows.h added, 692 ms with no image) and costs the `*-Windows.cpp` TUs
  that do want it a flat ~68 ms each to parse it through `WinInclude.h`
  instead.

  ```bash
  cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
        -DEACP_PCH=ON
  ```

- `EACP_BUILD_SPIRV` (default `ON` on Linux, `OFF` elsewhere) — builds
  `eacp-spirv`, glslang wrapped as a GLSL-to-SPIR-V compiler (a shallow
  ~75 MB checkout, about 5 s of build on a laptop, a minute on a 4-core CI
  runner). It is on where the Vulkan backend ships it and off on macOS and
  Windows, whose backends compile their own dialects; passing `ON` there
  builds the compiler and turns the GLSL compile checks in `GPUCodegenTests`,
  `GPUTests` and `UITests` back on, which is how to check the emitter on a
  Mac. Consumers test `if (TARGET eacp-spirv)`. Passing `OFF` on Linux is
  only meaningful together with `-DEACP_BUILD_GRAPHICS=OFF`: the Vulkan
  backend has no shader compiler in the OS, so a Linux graphics build without
  it stops at configure time and says so.

- `EACP_WEBVIEW_DEV` (default `OFF`) — skips the Vite production build and
  resource embedding for webview apps. The UI is served from the Vite dev
  server instead (`npm run dev` in the app's `web/` dir); the runtime already
  prefers a reachable dev server (`Options::Embedded::preferDevServer`).
  Schema codegen still emits TS into `web/src/generated` on every app build.

  ```bash
  cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
        -DEACP_WEBVIEW_DEV=ON
  ```

- `EACP_HOT_RELOAD` (default `OFF`) — dev or static mode for every app wired
  with `eacp_add_hot_reload(<app> <library> [SOURCES <files...>]
  [HOT_RELOAD <bool>])` that names no mode of its own (or an empty one). The
  call creates
  `<library>`, configured afterwards like any target: a static library linked
  into the app in static mode, a module the app loads in dev mode. An app's
  `HOT_RELOAD` wins over the option either way, and both in-tree examples
  pass `ON`. iOS, Android and the web are always static. Windows dev mode needs a
  Ninja generator, `cl` or clang-cl, x64 or ARM64 and the DLL C runtime
  (`/MD`); any other Windows build directory is static, and the configure
  line says why. It links the app with an export list of its own objects and
  every static library in its closure (`eacp_add_export_list`,
  `Lib/eacp/ExportList/README.md`), and turns link-time optimisation off for
  that closure in the whole build directory, so in a configuration that has
  it (Release) only `-DEACP_HOT_RELOAD=ON` gives dev mode; an app's own
  `HOT_RELOAD ON` leaves Release static and optimised. A configure prints
  `<app>: hot reload ON/OFF`. In dev mode the module's own links are routed to
  the app and reach it compile-only. An app lists its reloadable functions
  once with `EACP_RELOADABLE` and reaches them by type through
  `Plugins::Reloadable` (`create<T>()`, `function<F>()`;
  `Core/Plugins/Reloadable.h`, included directly, never through `Core.h`).
  What each mode builds, the module rules and `Plugins::Reloadable` are in
  [HotReload.md](HotReload.md).

  ```bash
  cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
        -DEACP_HOT_RELOAD=ON
  ```

- `EACP_PRECOMPILE_SHADERS` (default `ON`) — compiles the shaders of every app
  wired with `eacp_add_precompiled_shaders` (`CMake/PrecompiledShaders.cmake`)
  at build time and embeds the blobs, which each `ShaderLibrary` loads instead
  of compiling its source: an `<app>-shaders` host tool is built from the
  call's sources, each listing shaders in a self-registering
  `EACP_SHADER_SET() { visit<MyShader>(); }`, and run at build time into
  `<app>-PrecompiledShaders/`, embedded under `EacpShaders` with a
  declaration naming each shader class; a successful run deletes the blobs
  its manifest no longer lists. Each call embeds into a namespace of its
  target's own, so a static library and the app linking it can both call it
  and both sets load. `Apps/GPU/RotatingTriangle`
  and `Apps/GPU/Compute` use it, through `eacp_add_demo`'s `SHADERS`, which
  precompiles them into the gallery's `Gallery-GPU` library as one set.
  `OFF` leaves those apps compiling at run time, as
  does a cross-compile (iOS, Android) for now and a host that can compile none
  of the requested backends. An app gets its platform's own backend — `metal`
  on Apple, `dxbc` on Windows, `spirv` on Linux — unless its call names
  `BACKENDS`, and `EACP_PRECOMPILE_SHADER_BACKENDS` (default empty) overrides
  every call, so `-DEACP_PRECOMPILE_SHADER_BACKENDS=spirv` with
  `-DEACP_BUILD_SPIRV=ON` exercises the SPIR-V path on a Mac. A backend the
  host cannot compile is dropped with a `STATUS` line: Metal needs Xcode's
  Metal Toolchain component (`xcrun -sdk macosx metal --version` must run;
  `xcodebuild -downloadComponent MetalToolchain`),
  probed once per build directory as the cached `EACP_METAL_TOOLCHAIN_FOUND`
  (`-U` it after installing); DXBC needs a Windows host and SPIR-V
  `eacp-spirv`. A configure prints `<app>: precompiled shaders (<backends>)`
  or why there are none. The helper and the blob names are in
  [Lib/eacp/GPU/README.md](../Lib/eacp/GPU/README.md), "Compiling shaders at
  build time". The call's `CPU_KERNELS` flag also compiles generated C++ for
  the CPU compute backend into the app, needing neither `eacp-gpu` nor a
  shader backend; `OFF` and a cross-compile leave those kernels interpreted
  (the same README, "Compiling kernels for the CPU at build time").

- `EACP_PRECOMPILE_DXIL` (default `ON`) — wherever DXBC is precompiled, also
  precompiles DXIL with DXC for Shader Model 6.0 devices and embeds both; each
  device loads the one it runs (a Shader Model 6.0 device DXIL, unless the app
  prefers DXBC at run time), so an app needs no DXC on the user's machine.
  The build's DXC is `EACP_DXC_DIRECTORY` (default empty: the folder holding
  `dxcompiler.dll`) or the pinned release, downloaded once at configure time
  into `CPM_SOURCE_CACHE` or `<build>/_deps/eacp-dxc`; a configure that cannot
  get it fails and says to set `EACP_DXC_DIRECTORY` or turn this `OFF`.
  `EACP_PRECOMPILE_FXC_OPTIMIZATION` (default `default`; `skip`, `0`..`3`) is
  the level FXC compiles the precompiled DXBC at, independent of the run-time
  level.

- `EACP_VERBOSE_CONFIGURE` (default `OFF`) — prints the configure detail a
  clean configure leaves out: the FetchContent population of the
  `DOWNLOAD_ONLY` Vulkan sources, the pkg-config and `find_package` probes
  and the `check_*` results under them. CPM's own line per package is not
  part of that and prints either way: it names the source, the tag, and any
  local override, which is the one thing worth reading.
  `CMake/ConfigureLog.cmake` is the whole of it: it raises
  `CMAKE_MESSAGE_LOG_LEVEL` to `VERBOSE` and drops the `QUIET` it otherwise
  hands the finders. Warnings and errors sit above the log level, so nothing
  this hides is something that went wrong.

  ```bash
  cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
        -DEACP_VERBOSE_CONFIGURE=ON
  ```

- `EACP_HIDDEN_VISIBILITY` (default `ON`) — compiles eacp with hidden symbol
  visibility.

- `EACP_ENABLE_TESTS` and `EACP_ENABLE_EXAMPLES` (default on when eacp is
  the top-level project) — build `Tests/` and `Apps/`. A project consuming
  eacp through CPM gets neither unless it asks.

## Android

`-DCMAKE_SYSTEM_NAME=Android` configures with the NDK
`EACP_ANDROID_NDK_VERSION` locks to, else the one `$ANDROID_NDK_HOME` (or
`$ANDROID_NDK_ROOT`, `$ANDROID_NDK`) names, else the newest NDK in Android
Studio's SDK or `$ANDROID_HOME` (`CMake/AndroidToolchain.cmake`), for
`arm64-v8a` at `EACP_ANDROID_MIN_SDK` unless `-DANDROID_ABI` or
`-DANDROID_PLATFORM` say otherwise. An explicit `-DCMAKE_TOOLCHAIN_FILE` is used as given. The NDK is installed with Studio's
SDK Manager; eacp installs nothing. What the port itself is — input, network,
camera and permissions, the activity lifecycle, `Core`'s Android files — is
[Android.md](Android.md).

The configure writes an Android Studio project, which is how an app is built,
installed, run, debugged, signed and bundled for Google Play. The project is a
Gradle one with one module per `eacp_add_app`, whose `externalNativeBuild`
runs this `CMakeLists.txt` for that one target per ABI, given every
non-internal `EACP_*` and `CPM_*` cache variable of the generating configure
plus `CPM_SOURCE_CACHE`, so a module builds with the same options. It builds
the same sources too, and clones none of them:
`<build>/AndroidStudio/eacp-sources.cmake`, included at the top of every
module's configure, sets `CPM_<name>_SOURCE` to the source CPM recorded for
each package the generating configure fetched. A package the module was given
its own `CPM_<name>_SOURCE` for keeps it, and one whose recorded source is gone
by then is fetched as usual. The SDK is found once — `$ANDROID_HOME`,
`$ANDROID_SDK_ROOT`, else
Studio's default location — and the toolchain and the project use the same
one. `CMake/Android.cmake` writes it from the
templates and the Gradle wrapper in `CMake/Android/`.

- `EACP_ANDROID_STUDIO` (default `ON`) — write the project.
- `EACP_ANDROID_STUDIO_DIR` (default `<build>/AndroidStudio`) — where.
- `EACP_ANDROID_ABIS` (default `arm64-v8a;x86_64`) — the ABIs its modules
  build; the second is the emulator on an Intel host.
- `EACP_ANDROID_CLEARTEXT_TRAFFIC` (default `OFF`) — the manifest's
  `usesCleartextTraffic`, which decides whether `http://` and `ws://` reach
  any host, loopback included. Every manifest asks for `INTERNET` either way;
  an app asks for more with `eacp_add_app`'s `PERMISSIONS` (`CAMERA` is
  `android.permission.CAMERA`, a name with a dot is taken as it is), and
  `CAMERA` adds an optional `android.hardware.camera.any` feature beside it.
  A dangerous permission is still asked for at run time, through
  `Android::requestPermission` (`Core/Android/Permissions-Android.h`).
- `EACP_ANDROID_SDK` (default: the SDK found above) — Gradle's `sdk.dir`.
- `EACP_ANDROID_MIN_SDK` (default `33`) — `minSdk` and the level a configure
  compiles for: eacp's floor, an app's decision. The NDK carries every level's
  sysroot, so nothing installed decides it.
- `EACP_ANDROID_TARGET_SDK` (default `35`) — `targetSdk`.
- `EACP_ANDROID_COMPILE_SDK` (default empty) — `compileSdk`. Empty is the
  newest platform under `<sdk>/platforms`, previews skipped; with none
  installed it is the target level, with a warning, and Gradle downloads it on
  sync once the SDK licenses are accepted. Below the target level fails the
  configure.
- `EACP_ANDROID_GRADLE_PLUGIN` (default `9.4.1`) and `EACP_ANDROID_GRADLE`
  (default `9.8.0`) — the Android Gradle Plugin and Gradle, a tested pair an
  app may raise. Both are downloaded, not installed, so nothing on the machine
  picks them.

The module's `ndkVersion` is the NDK the configure compiled with, so a
project's own toolchain file carries through to Studio.

Gradle runs the CMake that ran the configure and looks for Ninja beside it,
in the SDK's own CMake package, or on its PATH. `ResEmbed`'s generator is
built for the host inside each module's configure, as on every cross build,
so the host needs a C++ compiler; the Ninja Gradle found is handed to that
configure too, so Studio started from the Dock, with no shell `PATH`, builds.
[`Apps/Android/README.md`](../Apps/Android/README.md) is the walkthrough.

Of the examples, an Android build takes `Apps/Android`, `Apps/GPU`, `Apps/UI`
(`SVGDocument` included), `Apps/SVG` and `CameraViewDemo` from `Apps/Camera` —
each an `eacp_add_app` or a gallery demo, which Android always builds as an
app of its own ("Example gallery", below) since an app has no command
line to pick a demo with, so each is a module of the project — and leaves out
the rest, which are console tools, plugin hosts or need a capability Android
lacks; the capability gates below still apply inside the five, so the GPU
examples that paint a 2D overlay stay out.

`Core` reaches the framework through JNI where Android has no C API
(`Core/Android/Jni.h`), with the application `Context` from
`Jni::setContext`, else `ActivityThread.currentApplication()`, and the activity
itself from `Jni::activity`. A runtime permission is `Android::hasPermission`
and `Android::requestPermission` (`Core/Android/Permissions-Android.h`); since
NativeActivity never hands native code the dialog's result, a request is
answered on the main thread when the activity resumes after the pause the
dialog caused, and every caller waiting on that permission with it. `Clipboard` is
`ClipboardManager` (`App/Clipboard-Android.cpp`): text only, `copyFiles`
returns false, `getFiles` and `getImage` are empty, and a read is empty while the app lacks focus.
`Apps::showAlert` is an `AlertDialog` over the activity
(`App/Alert-Android.cpp`; `Docs/Android.md`, "Alerts").
`Apps::openExternalURL` is an `ACTION_VIEW` intent; the file pickers return
`nullopt` at once, a Storage Access Framework picker needing activity-result
plumbing NativeActivity does not have. `FilePath::appDataDirectory()` is
`getFilesDir()` and `cacheDirectory()` is `getCacheDir()`, so
`appSupportDirectory()` and `appCacheDirectory()` land under each.
`Files::executablePath()` is the app's own `lib<Target>.so` (the process is the
zygote's `app_process64`), so the fallback app name is the target's;
`resourcesDirectory()` and `getBundleResourcePath()` are empty in an app,
whose resources are APK assets with no path, readable only through
`AAssetManager`, which eacp does not wrap yet. A binary run from `adb shell` is its own executable, with its
resources beside it, as on desktop Linux.

Android has no 2D `Context`, but it does have the image codecs:
`Image-Android.cpp` decodes through `BitmapFactory.decodeByteArray` into an
unpremultiplied `ARGB_8888` bitmap and encodes through `Bitmap.compress`, the
pixels crossing with jnigraphics (`eacp-graphics` links it PRIVATE), so
`Image::decode`, `load`, `encode` and `save` behave as on Apple and Windows,
from any thread. `isSystemDarkMode()` reads the night bit of the activity's
current configuration (`SystemAppearance-Android.cpp`).
`SystemAppearanceObserver` never calls back here, nor on Linux or the web; a
caller asks again.

## Web

`-DCMAKE_TOOLCHAIN_FILE=<emscripten>/cmake/Modules/Platform/Emscripten.cmake`,
or `emcmake cmake ...`, configures the web target: wasm32, one-threaded unless an app says `THREADS`,
`Core`, `Network`, the device-free pieces below, and `Graphics`, `GPU`,
`Text`, `UI` and `SVG` on a canvas, WebGPU and the FreeType rasterizer.
`CMake/Web.cmake` is included before any target, so every object, dependencies
included, is compiled with `-fwasm-exceptions` (and atomics, below), and the top-level 64-bit check
lets wasm32 through. The examples are what the capability variables let
through, plus `Apps/Web`. An app is an
`eacp_add_app`, which there calls `eacp_web_executable(<app>)` itself (with
the `NESTED_PUMP`, `CONSOLE`, `THREADS` and `COMPANION` it was given; a plain
`add_executable` calls it directly), which links it with a growable memory, a 1 MB stack and `-sEXIT_RUNTIME=1` and gives it an
`<app>-run` target, not part of `all`, that opens it in the default browser;
`eacp_web_add_app_tests(<app>)` makes
its node and headless Chrome runs ctest entries. `eacp_add_plugin` is a
configure `FATAL_ERROR` there, since the web loads no dynamic libraries. These
cache variables are the target's own:

- `CMAKE_CROSSCOMPILING_EMULATOR` — the node that runs the launchers and the
  app entries. The Emscripten toolchain supplies it — `emcmake` names it, the
  toolchain file alone takes the `node` on `PATH` — and where it has none it
  is the test node.
- `EACP_WEB_TEST_NODE` — the node, and its flags, for the test suites, which
  link JSPI: the first of the emulator, `/opt/homebrew/bin/node` and
  `/usr/local/bin/node` that has `WebAssembly.Suspending` (node 25 or later;
  node 22 cannot). A node 24 has it only behind a flag, which configure does
  not try: `-DEACP_WEB_TEST_NODE="<node>;--experimental-wasm-jspi"`.
- `EACP_WEB_CHROME` — the Chrome, found once at configure, that the
  `<app>Headless` ctest entries run in; those entries exist only when one is
  found, and a `STATUS` line says when none was.
- `EACP_WEB_TEST_CASE_GROUPS` (default empty) — test groups of the web suites
  registered as one ctest entry per case (`<group>/<case>`, run with
  `--test`) rather than one per group, so that `ctest -E` can leave out a
  single case. The web CI lane names `PackedHalf` and `Intrinsics`.
- `EACP_WEB_SINGLE_FILE` (default `ON`) — links every executable that can run
  in a browser `-sSINGLE_FILE=1`, its wasm embedded in its `.js`, so its page,
  `<app>-run` and the `web-gallery` folder open from `file://` with no server.
  `OFF` keeps `<app>.wasm` beside the `.js`, which a page fetches only over
  http, and `<app>-run` then serves the page as it does for an app with a
  companion.
- `EACP_WEB_DWARF` (default `ON`) — keeps DWARF in Debug (and RelWithDebInfo)
  web executables, which Chrome's DevTools (with the C/C++ DWARF extension)
  maps back to C++ source. `OFF` links them `-g0 --profiling-funcs`: function
  names only, so stack traces still name their frames, and assertions stay
  on. The Debug `Gallery.js` drops from 108 MB to 29 MB, and each
  `<app>Headless` entry loads over a second sooner; the web CI lane sets it.
- `EACP_WEB_DEFAULT_FONTS` (default `ON`) — embeds DejaVu Sans and DejaVu
  Sans Mono (`ThirdParty/DejaVu`) into `eacp-text`, so every app that links
  it has the default families: 2,135,464 bytes of wasm (0.75 MB brotli). `OFF`
  is for an app that registers fonts of its own with
  `Text::registerMemoryFont`; with nothing registered no family resolves.
- `EACP_WEB_ATOMICS` (default `ON`) — compiles every web object with
  `-matomics -mbulk-memory`, so the one build of `eacp-core` links into both
  one-thread executables and `THREADS` ones (`-pthread`), the thread mode
  being chosen at link time. `OFF` makes `THREADS` a configure error.
- `EACP_WEB_SIMD` (default `ON`) — compiles every web object with
  `-msimd128`, and sets `ESIMD_WASM_SIMD` to match, so ESIMD uses its SIMD128
  kernels. It is chosen for the whole build, not per app: a browser without
  WebAssembly SIMD refuses to load the module at all. `OFF` is a scalar build
  for such a browser.
- `EACP_WEB_PTHREAD_POOL_SIZE` (default `4`) — the workers a `THREADS`
  executable starts with (`-sPTHREAD_POOL_SIZE`). A browser cannot start
  another without its main thread yielding, so size it to the threads the
  app starts before that. `eacp-web-threads` passes it to its consumers as a
  compile definition of the same name, for sizing a pool to it. A `THREADS`
  app's `<app>-run` and ctest entries serve its page cross-origin isolated
  (`Launch.mjs --isolated`), and `web-gallery` leaves it out.

[Web.md](Web.md) is the account: the loop and `run()`/`quit()`, the nested
pump, threads, the network's browser differences, text and its fonts, the
file system and the tests.

## A local Miro source

Miro is fetched via CPM from `eyalamirmusic/Miro` by default. To work against
a local checkout while co-developing both repos, pass
`-DCPM_Miro_SOURCE=$HOME/Code/Miro` at configure time; CPM honours
`CPM_<Name>_SOURCE` and uses the local path instead of the fetch.

```bash
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
      -DCPM_Miro_SOURCE=$HOME/Code/Miro
```

Use `$HOME`, not `~`. CMake does not expand `~`, and shell tilde expansion is
suppressed inside quotes, so `-DCPM_Miro_SOURCE="~/Code/Miro"` silently
configures against a non-existent path and fails later with errors like
`Unknown CMake command "miro_add_type_export"`.

## App targets

An app bundle is set up with the functions in `CMake/TargetSetup.cmake`, which
a project that fetches eacp has as well:

- `set_default_target_setting(target)` — the warning level, LTO in Release,
  and on Apple the bundle's `Info.plist` from eacp's template
  (`CMake/macOSBundleInfo.plist.in`, or the iOS one), unless the target
  already has one.
- `eacp_set_gui_subsystem(target)` — a windowed app on Windows, and the app's
  name and version stamped into the binary.
- `eacp_set_app_icon(target IMAGE ...)` — the at-rest icon.
- `eacp_add_plist_entries(target key [ARRAY] [INTEGER] value ...)` — keys
  added to the template's plist, for the usage description macOS wants before
  it grants the camera or the microphone, or `LSUIElement` for a menu-bar app.
  `TRUE` and `FALSE` become booleans, a list of more than one item an array of
  strings, anything else a string. `ARRAY` between the key and the value makes
  it an array however many items it has, so one item stays an array
  (`UIBackgroundModes ARRAY audio`); `INTEGER` makes it an integer, or with a
  list or `ARRAY` an array of integers, and an item that is not a whole number
  is a configure error. A string that is the word `ARRAY` or `INTEGER` cannot
  be given. Calls accumulate, and may come before or after
  `set_default_target_setting`.

```cmake
eacp_add_plist_entries(MyApp
        NSMicrophoneUsageDescription "MyApp listens to transcribe what it hears."
        LSUIElement TRUE
        UIBackgroundModes ARRAY audio  # <array><string>audio</string></array>
        UIDeviceFamily INTEGER "1;2"   # <array><integer>1</integer>...
        MyBuildNumber INTEGER 42)      # <integer>42</integer>
```

`eacp_add_app`'s `ORIENTATION`, `IPAD_ORIENTATION` and `DEVICE_FAMILY` write
the iOS keys that come up in every app (`CMake/TargetSetup.cmake`):

- `ORIENTATION <orientation>...` — `UISupportedInterfaceOrientations`, and
  Android's `screenOrientation`: any of `portrait`, `portrait-upside-down`,
  `landscape` (either way up) and `all`. `ORIENTATION portrait landscape` is
  every orientation but upside down. Unset, the device rotates the app.
- `IPAD_ORIENTATION <orientation>...` — the same words, for
  `UISupportedInterfaceOrientations~ipad`. An iPad takes `ORIENTATION`'s
  without it, and an iPad app that allows multitasking has to list all four
  (`IPAD_ORIENTATION all`). iOS only.
- `DEVICE_FAMILY iphone|ipad...` — `UIDeviceFamily` (iPhone 1, iPad 2, as
  integers), which a Ninja build has no other way to set, and Xcode's
  `TARGETED_DEVICE_FAMILY` to match. Unset, iPhone only. iOS only.

```cmake
eacp_add_app(MyApp Main.cpp
        ORIENTATION portrait landscape
        IPAD_ORIENTATION all
        DEVICE_FAMILY iphone ipad)
```

The generated template lands in the target's binary directory as
`<target>-Info.plist.in`. `eacp_append_plist_xml(target xml)` appends raw
`<key>`/value XML to it, for a value neither function can express (a
dictionary or a date). An app that needs more than that sets
`MACOSX_BUNDLE_INFO_PLIST` to a template of its own, which
`set_default_target_setting` leaves alone. `Tests/AppleSetup` reads every
kind of entry back from a fixture app's template on macOS and on iOS. The
template paths are
`EACP_MACOS_PLIST` and `EACP_IOS_PLIST`, published when `TargetSetup` is
included, so a project that fetches eacp reads them without running
`eacp_default_setup()`.

The deployment floors are macOS 11.0 and iOS 15.0, Xcode 27's simulator
floor. `CMake/AppleSetup.cmake` claims `CMAKE_OSX_DEPLOYMENT_TARGET` only
when nothing has filled it, so `-DCMAKE_OSX_DEPLOYMENT_TARGET=...` on the
command line wins on both.

iOS signing works the same way. `eacp_default_setup()` signs with
`EACP_APPLE_DEVELOPMENT_TEAM` (a cache variable, eacp's own team by default,
empty for none) and the `iPhone Developer` identity, but only where the project
leaves `CMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM` and
`CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY` unset. The defaults are applied at
the end of the top-level directory, so a project's own team wins however it
sets it: on the command line, or as a normal variable or a cache entry, before
or after eacp's setup runs, and an empty team included.
`Tests/AppleSetup` checks each of those against the generated Xcode project.

## Example gallery

eacp's own examples are demos, which every module under `Apps` compiles into
one executable, `Gallery` (`Apps/Gallery`), since a link per example was most
of what building them cost. A few stay `eacp_add_app` targets
(`CMake/TargetSetup.cmake`): the `Apps/Web` and `Apps/Android` hello apps,
the two `HotReload` apps (the library each reloads belongs to one
executable) and `Apps/ML/Spike` (its deployment target and ARC flags would
apply to the whole gallery); the plugin modules under `Apps/Plugins` and
`WebViewReactAnimPlugin` are libraries a host loads. Every demo is in a
gallery, except on Android and iOS (below). The
functions are in `Apps/Gallery/Gallery.cmake`, for eacp's examples only, and
the code the demos share is `eacp-gallery` (`Apps/Gallery`), which nothing in
`Lib` or `Tests` links:

- `eacp_add_demo(<demo> SOURCES ... [CONSOLE] [NESTED_PUMP] [X11]
  [WEB_THREADS] [MODULE ...] [LINKS ...] [SHADERS ...] [DESCRIPTION ...] [ICON ...]
  [DISPLAY_NAME ...] [BUNDLE_ID ...] [ORIENTATION ...] [PERMISSIONS ...]
  [PLIST <key> [ARRAY] [INTEGER] <value>...])` — adds a demo, called in the module's own directory and
  gated there on the capability variables. `MODULE`, the directory's name
  unless given, is what the launcher groups it under. `CONSOLE` says it prints
  rather than opens a window, and `NESTED_PUMP` that it blocks in its body
  (`eacp_add_app`'s flags; the second matters on the web only). `WEB_THREADS`
  also builds, on the web only, `<demo>Threads`: the same sources, `LINKS`
  and `SHADERS` as an app of its own linked `THREADS`, with its own
  `<demo>Threads-run` and no `web-gallery` entry, since the web Gallery is
  one-thread (`ParallelFractal`); what `eacp_demo_target` or a
  `res_embed_add` adds to the demo does not reach it. Its sources go
  in `Gallery-<Module>`, an `OBJECT` library in the module's directory linked
  into `Gallery`: in that directory so that a `res_embed_add` or other custom
  command attaches to it, and objects rather than an archive so that a
  self-registering source is linked whether or not anything names it.
  `SHADERS` are its `eacp_add_precompiled_shaders` sources: every `SHADERS`
  of one module goes into one call on its `Gallery-<Module>` library, made
  once the module's directory is done (`RotatingTriangle` and `Compute`).
  Every other demo's shaders, declared by no set, compile at run time without
  a word; only a declared shader's missing blob is logged
  ([GPU README](../Lib/eacp/GPU/README.md), "Precompiled shaders"). `X11`
  says the demo
  keeps the X11 preference the GTK `WebView` asks for on Linux
  ([Linux.md](Linux.md), "The window system"); every other gallery process,
  the launcher included, withdraws it, so it stays on Wayland. Every
  `Apps/WebView` and `Apps/Mixed` demo passes it; elsewhere it means nothing.
  `ICON`, `DISPLAY_NAME`, `BUNDLE_ID`, `ORIENTATION` and `PERMISSIONS` are the
  app's on Android and iOS (`eacp_add_app`'s), where every demo is an app of
  its own; a gallery ignores them. `PLIST` entries are Info.plist entries
  (`eacp_add_plist_entries`, `ARRAY` and `INTEGER` included): the demo's own
  app's on iOS, or else its gallery's, gathered from all its demos, where two
  demos may give one key only with the same value and type (a different one
  is a configure error).
- `eacp_demo_target(<out_var> <demo>)` — the target a demo's sources are
  compiled in, its module's library or its own app on Android and iOS, for
  what it adds beyond those arguments (`res_embed_add`).
- `eacp_demo_launch(<target_var> <arguments_var> <demo>)` — the executable and
  arguments that run one demo, for a test, both empty when the demo was not
  added. The web lane in `Tests/CMakeLists.txt` runs each example it tests
  this way when it is a demo and as its own target otherwise, passing any
  companion through `eacp_web_add_app_tests(... COMPANION <script>)`, and
  every windowed demo of the web's `Gallery` in headless Chrome for a few
  seconds (`RUN_FOR`, [Web.md](Web.md), "Testing"), so a new windowed demo is
  run there with no test of its own.

A demo that starts its own executable again (a child process of itself) passes
`Gallery::relaunchArguments()` first (`Apps/Gallery/Demo.h`): `--demo <name>`
in a gallery, so the child runs the demo rather than the launcher, and nothing
in an app of its own; `Gallery::isInGallery()` says which.

Wherever there is text (`EACP_HAS_TEXT`), `eacp-gallery` links `eacp-ui` and
holds what the component-tier demos share: `Gallery::HostStatsBar` (a footer
line of the host's last-frame figures, `describe`d by the demo, that repaints
itself until they settle), `Gallery::DemoPage<Content>` (a title, the content
and that footer), `Gallery::LabelledControl<Control>` (a knob or fader with
its name over it and its value under it), and `Gallery::runOrSnapshot<Host>`
(`HostSnapshot.h`: a host in a window, or with a PNG path on the command line
rendered headlessly at the window's size and saved, footers repainted between
the two frames it takes; `saveSnapshot` is the headless part alone).

A gallery running `--demo <name>` calls `Platform::overrideAppName(<name>)`
first, so the demo is the app it was as a standalone executable:
`getAppName()`, `FilePath::appSupportDirectory()` and `appCacheDirectory()`,
the OnlineResources default folder, the Core ML default cache (company-wide
when a company is set, else e.g. `~/Library/Caches/MLProjection/CoreML`) and
the Windows WebView2 data folder (`%LOCALAPPDATA%\<demo>\WebView2`) are all
named after the demo. Folders a demo names explicitly are unchanged.

An example moved into the gallery follows these conventions:

- The demo is named as its old target was, so tests, docs and habits that
  name it still find it.
- Every `res_embed_add` `NAMESPACE`, and every vite or WebView resource
  namespace, is unique across the whole gallery: prefix it with the demo's
  name.
- The `EACP_DEMO` body ends with an explicit `return`.
- Gating on capability variables lives in the module's `CMakeLists.txt`,
  around the `eacp_add_demo` call.
- Everything the demo defines — types, helpers, `using` declarations — is
  inside `namespace <demo>Demo`, with no file-local name that could collide
  with another demo's in a unity batch.
- `Console` stays the first module `Apps/CMakeLists.txt` adds: the
  launcher's `--live` self-test launches the first console demo.

A demo source defines `EACP_DEMO(<demo>) { ... }` (`Apps/Gallery/Demo.h`) where
it had `main()`, with the same body, `argc` and `argv` included, and keeps the
rest in `namespace <demo>Demo`, so the demos of one executable stay apart. The
gallery's `main()` and its table of demos — name, description, module and
kind, the modules in the order `Apps` adds them — are generated once `Apps` is
done. `--demo <name> [args...]` runs one with the arguments after its name and
`--list` prints the names and descriptions.

With no argument the desktop gallery opens its launcher (`Apps/Gallery/Launcher`,
drawn by the component tier): the demos under a heading per module, the
selected one's name, kind and description, and Launch, which a double-click
does too. Each launch is a child process of the gallery's own executable
(`Files::executablePath()`) with `--demo <name>`, so a demo has its own event
loop and windows, and one that quits or crashes takes nothing else down. A
windowed demo opens its window and prints wherever the gallery does; a
`CONSOLE` one gets a window of the launcher's showing its stdout and stderr,
merged, as they arrive (the child's stdout is unbuffered for it), followed to
the end unless scrolled back, with a Stop button and, once it ends, its exit
code. Closing a console window ends its demo, and quitting the launcher ends
every demo still running, windowed ones included. On Windows the gallery is a
GUI-subsystem app; started from a terminal with an argument it attaches to
the terminal's console for whichever of stdout and stderr is not already
redirected, so `--list` and a console demo print there (the prompt comes back
at once, as for any GUI app), while the launcher's children write into its
pipes. `Gallery --self-test` (ctest's `GallerySelfTest`) checks the grouping,
the launcher's selection and Launch, and a child's output and exit code
captured into a console view; `--live` adds the launcher window launching a
console and a windowed demo, `--run <demo> [args...]` a real console demo
through the same capture, and `--snapshot <dir>` PNGs of the launcher and a
console window.

On the web there are no child processes: the page takes the same arguments,
`Gallery.html?arg=--demo&arg=<name>`, and with none prints the list and runs
the first demo; the `web-gallery` list is the launcher there, showing each
demo as an entry of its own linking to its page. The demos are split in two
executables on the web by what the page needs: `Gallery` the windowed ones,
and `ConsoleGallery` every `CONSOLE` one, `NESTED_PUMP` or not, linked with
the nested pump and so needing JSPI, so that no windowed demo asks the
browser for it; a windowed `NESTED_PUMP` demo has no gallery there and is a
configure error. Android and iOS build every demo as an app of its own, an
app started from the home screen having no command line to pick one with,
with a generated `main()` that calls the demo's body.

## Who owns the process

Every statically linked eacp copy in a process (the executable's, and one per
library that links eacp) answers three questions about itself
(`Core/Plugins/ModuleInfo.h`):

- **Identity**: the image the copy is compiled into, which keys the per-image
  OS registrations that must not collide between copies, such as Win32 window
  classes (`getCurrentModuleHandle`, `getCurrentModulePath`,
  `getModuleIdentitySuffix`).
- **Role**: is the copy the application, or a guest in a process someone else
  owns (`Platform::isStandalone()`/`isDLL()`)? A guest does not run the loop in
  `Apps::run<T>()`, defers alerts to its host, and on Linux attaches to an
  eacp host's root loop and prefers X11.
- **Product image**: the image that is the application to the user and the
  OS: what `Files::applicationPath()` names, where the Windows icon is loaded
  from, what the WebView2 data folder is named after unless
  `Platform::overrideAppName` gave the app a name (`getProductModulePath`,
  `getProductModuleHandle`).

A copy in the executable is the application and its product is the
executable; a copy in a library is a guest and its product is its library.
Both are decided from the loaded images by address (the executable's `HMODULE`
on Windows, the Mach-O file type on macOS, the main program's `PT_LOAD`
segments from `dl_iterate_phdr` on Linux), never from paths, so a bare name on
`PATH`, a rewritten `argv[0]` or a `chdir` after a relative launch change
nothing. On Linux the executable's path is `/proc/self/exe`, so under an
explicitly invoked loader (`ld.so ./app`) `applicationPath()` names the loader.
Android's app is a library NativeActivity loads, and `isDLL()` is false there.
A web program is one wasm module with no dynamic linking, so its copy is always
the application and the only image.

A thin launcher whose application, eacp included, lives in a library it links
claims that library's copy, which then is the application with the launcher as
its product, while its identity stays the library:

```cpp
// In the library
EACP_PLUGIN_EXPORT const void* myAppModuleAddress()
{
    return eacp::Plugins::getCurrentModuleAddress();
}

// In the executable
#include <eacp/Core/Plugins/ClaimCopy.h>

extern "C" const void* myAppModuleAddress();
EACP_CLAIM_COPY(myAppModuleAddress());
```

```cmake
target_link_libraries(MyLauncher PRIVATE MyAppLibrary)
eacp_claim_copy(MyLauncher)
```

The macro defines `eacpClaimedCopy`, which each copy looks up in the
executable alone and compares by image with its own, so any other copy, such
as a plugin the launcher loads, is still a guest. It is read in the copy's
first static initialiser, before the executable's C runtime is up, so the
expression must be a plain call into the library, not `&importedFunction`
(on Windows the executable's import thunk). `eacp_claim_copy` exports the
symbol on Linux (`--export-dynamic-symbol`: GNU ld 2.35+, gold, lld 11+, mold),
and without it the macro's `static_assert` fails the build on every platform.
The launcher must link the library rather than `dlopen` it, and should carry
no eacp copy of its own, or two copies would both own the loop.
`Tests/Core/ModuleRoleTests.cpp` covers the claim, and
`ModuleInfoTests-Posix.cpp` launches a standalone binary every way that used
to fool the Linux check.

## Capability variables

The top-level `CMakeLists.txt` decides this once, in eleven capability variables
that `Lib`, `Apps` and `Tests` all read rather than restating the platform test.
Eight decide what draws (and, last of them, Core ML); of them
`EACP_HAS_DRAW`, `EACP_HAS_GPU` and `EACP_HAS_TEXT` are on for the web, a
window being a `<canvas>`, the GPU WebGPU and text the FreeType rasterizer
over fonts the build embeds ([Web.md](Web.md)). The three drawing ones are on
together on every platform that draws — they
stay three nested variables because each gates a different set of modules, and
a new port reaches them one at a time; the next four hang off
`EACP_HAS_DRAW` and are Apple/Windows-only, capture excepted, which Android
has too, video, which desktop Linux has too, and the WebView, which desktop Linux has wherever WebKitGTK 4.1 or
WPE WebKit 2.0 is installed, and `EACP_HAS_COREML` hangs off
`EACP_HAS_GPU` and is Apple-only. `Core` and `Network` need none of them:
`Core` builds on every platform, and `Network` is unconditional too, over
NSURLSession and Network.framework on Apple, WinHTTP on Windows, libcurl on
Linux, Java's `HttpURLConnection` and sockets through JNI on Android and the
runtime's `fetch()` and `WebSocket` on the web, and the WebView page bridge
over its RPC, `eacp-ui-network` and their tests build with it. The other three
decide what the host can run rather than what it draws: `EACP_HAS_THREADS` and
`EACP_HAS_SOCKETS` are on everywhere but the web, and
`EACP_HAS_ALLOCATION_CHECKS` on macOS and desktop Linux:

| Variable | On when | Gates |
| --- | --- | --- |
| `EACP_HAS_DRAW` | `EACP_BUILD_GRAPHICS`, and Apple, Windows, Linux, Android or the web | `Graphics` — `EmbeddedView` with it, embedding being a windowing feature rather than a drawing one, though Android and the web have none — `Share` (the share sheet and the photo library, `unsupported` but on Apple), `Tests/Graphics` and `Tests/Share`; `Vision` (hand pose: Vision on Apple, an always-empty fallback elsewhere) and `Tests/Vision` (not on iOS or the web) |
| `EACP_HAS_GPU` | `EACP_HAS_DRAW`, and Apple, Windows, Linux, Android or the web | `GPU`, `GPUWidgets`, `Sprites`, their tests, `Apps/GPU` and `Apps/Plugins` (not on Android or the web, which load no dynamic library) |
| `EACP_HAS_TEXT` | `EACP_HAS_GPU`, and Apple, Windows, Linux, Android or the web | `Text`, `UI`, `SVG` (`SVGComponent`, its only renderer), their tests, `Apps/UI` (`SVGDocument` included), `Apps/SVG` and the GPU examples that draw glyphs |
| `EACP_HAS_CONTEXT` | `EACP_HAS_DRAW`, and Apple or Windows | the platform's own 2D tier: `Graphics::Context`, `Font`, `TextMetrics`, `TextInput`, the retained layers and layer views, the image codecs (Android and Linux have those without the rest) — and so the examples that paint a 2D overlay, and `Apps/Graphics`'s 2D apps (the directory itself is added with `EACP_HAS_CONTEXT`, or with `EACP_HAS_TEXT` off Linux for its component apps, so on the web too) |
| `EACP_HAS_CAPTURE` | `EACP_HAS_DRAW`, and Apple, Windows, Linux or Android | `Camera`, `CameraView`, their tests (not on iOS), `Apps/Camera` and `MixedViews` from `Apps/Mixed` (not on Linux, where the page is an X11 window that hides the camera under it). Desktop Linux needs the kernel's headers alone, no package ([Linux.md](Linux.md), "Camera") |
| `EACP_HAS_VIDEO` | `EACP_HAS_GPU`, and Apple, Windows or desktop Linux | `Video`, `VideoView`, `VideoTests` (on iOS an app the simulator runs), `VideoRecorderDemo` and `Apps/Video`. On iOS the Screen capture tier is unavailable. On Linux recording and decoding take OpenH264 at run time, recording has the Snapshot mode alone, decoding takes no B-frames, which leaves out the `DownloadAndPlay` demo, and `VideoTests` lists the tests that need a codec as skipped where OpenH264 does not load |
| `EACP_HAS_WEBVIEW` | `EACP_HAS_DRAW` and `EACP_BUILD_WEBVIEW`, and Apple or Windows; or `EACP_HAS_GPU` and `EACP_BUILD_WEBVIEW` on desktop Linux where the WebKit `EACP_LINUX_WEBVIEW_BACKEND` asks for is found | the native `WebView`: WKWebView, WebView2, and on Linux WebKitGTK 4.1 in a helper process embedded over XEmbed (`gtk`) or WPE WebKit presented through a `GPUView` child, with no input yet (`wpe`) |
| `EACP_HAS_COREML` | `EACP_HAS_GPU`, and Apple | `eacp-ml`, the Core ML runner, `MLTests` and `Apps/ML` |
| `EACP_HAS_THREADS` | not Emscripten | threads a body can run on: `MutexTests`, `ThreadTests` and `ThreadPoolTests` (`ThreadlessTests-Web.cpp` without), and in `Network` the worker-thread async calls, parallel chunk downloads and `OnlineResource`'s threaded fetch (the web's own asynchronous ones without) |
| `EACP_HAS_SOCKETS` | not Emscripten | sockets of eacp's own: `HTTPServer`, `TCP`, `UDP`, `IPC`, `WebSocket::Server`, `eacp-network-json`, the HTTP and IPC RPC transports, and the `NetworkTests` cases that start a server |
| `EACP_HAS_ALLOCATION_CHECKS` | macOS and desktop Linux | an executable that can replace `malloc` and `free` for itself: the `ScopedMemoryAllocations` fetch and `RealtimeTests`, whose device cases also need `EACP_HAS_GPU` |

`EACP_HAS_CONTEXT` is also a compile definition on `eacp-graphics`, so the
`Graphics.h` umbrella leaves the 2D-tier headers out where it is off and a
caller reaching one fails to compile rather than to link. `EACP_HAS_COREML` is
one on `eacp-ml` in the same way, and `EACP_HAS_SOCKETS` on `eacp-network`,
read by the `Network.h` umbrella. `EACP_HAS_THREADS` is not a compile
definition: code asks `Platform::hasThreads()`, a run-time answer, so a
`Thread` refuses to start and a `ThreadPool` runs its work on the main thread
where it is false. On the web that is decided per executable at link time, not
by `EACP_HAS_THREADS`: a `THREADS` one has threads, though the code
`EACP_HAS_THREADS` gates is still left out of its build ([Web.md](Web.md),
"Threads").

All ten are also published as `INTERNAL` cache entries, so a project that
takes eacp with `add_subdirectory` or CPM — where eacp's own normal variables
stay in its child scope — reads them like any other variable once the call has
returned, and gates its own targets on them rather than probing for a target:

```cmake
CPMAddPackage("gh:eyalamirmusic/eacp#develop")

if (EACP_HAS_TEXT)
    add_subdirectory(MyUIComponents)
endif ()
```

The cache entry is forced to what this configure decided every time, so it is
never stale after a reconfigure; read it only after eacp has been added, since
before that it holds the previous run's answer, or nothing on a first one.
[Consuming.md](Consuming.md) is the whole setup for such a project: the fetch
under the name `eacp`, the options worth setting, an app and a test target.

## The pieces that build everywhere

Four pieces of the gated modules are portable and so sit outside all seven
drawing variables: they are built and tested on every platform, Linux and the
web included, because none touches a device. `eacp-gpu-codegen` is the shader EDSL and the MSL, HLSL and GLSL
emitters — string generation with no GPU under it, checked by
`GPUCodegenTests`. `eacp-cpu-compute` runs the kernels that EDSL records on the
CPU, checked by `CpuComputeTests` and timed by `CpuComputeBench`; it is also
what gives `GPUCodegenTests` and `GPUTests` a numeric half that runs with no
device, so the Linux lanes without a driver check what a kernel computes, not
only that its GLSL compiles — every lane checks a kernel's numbers through a
CPU half that never self-skips, and one with a device cross-checks the emitted
kernel against the interpreter. `eacp-webview-bridge` is the page bridge over a
`ScriptHost` rather than over a web view, checked by `ScriptHostTests`. And
`eacp-ml-graph` is the graph builder and the MIL, protobuf and blob writers —
bytes in and bytes out, with no Core ML under it — checked by `MLGraphTests`.

A fifth, `eacp-spirv` (`GPU/Spirv/`), wraps glslang as a GLSL-to-SPIR-V compiler
(`SpirvTests`) and is built on Linux only by default: the Vulkan backend is the
one that ships it, and the two Linux lanes without a Vulkan device build it
too, so the GLSL dialect is compiled for real there before any device is
involved — every GLSL source `GPUCodegenTests` emits, every hand-written GLSL
twin in `GPUTests` and every module shader `UITests` reaches is compiled by
glslang as part of the test. The hand-written shaders a suite carries are files
rather than string literals: one per dialect (`.metal`, `.hlsl`, `.glsl`,
`.wgsl`) under the suite's `Shaders/` directory — `Tests/GPU/Shaders/<suite>/`,
`Tests/Spirv/Shaders/` — embedded by `eacp_embed_test_shaders`
(`Tests/CMakeLists.txt`) through ResEmbed, keyed by their path there, and read
back with `testShaderFile` (`Tests/TestShaders.h`) or, for the four twins at
once, `Tests/GPU/Common.h`'s `nativeShaderSource("<suite>/<name>")`, which
hands each backend its own dialect. A shader a test composes per format or
type stays in the code. macOS and Windows skip the fetch; passing
`-DEACP_BUILD_SPIRV=ON` there builds it and turns those checks on. Passing
`OFF` on Linux is only meaningful together with `-DEACP_BUILD_GRAPHICS=OFF`:
the Vulkan backend has no shader compiler in the OS, so a Linux graphics build
without it stops at configure time and says so.

## Continuous integration

`.github/workflows/build.yml` builds and runs the test suite on macOS
(universal), Windows x64 and ARM64 (MSVC and clang-cl) and Linux (GCC, Clang,
and a Clang lane that runs the graphics backend on lavapipe under a headless
Weston and then under an Xvfb — all three build it and the WebKitGTK
WebView, one has a device, a compositor and an X server to run them on — plus
a fourth Linux lane for the WPE WebView, below), builds every iOS target for
the arm64 simulator with Ninja, and builds
Android: an Ubuntu lane installs a pinned NDK with `sdkmanager`, configures
against it with `-DCMAKE_SYSTEM_NAME=Android` and builds `HelloGPU` and
`HelloNetwork` for `arm64-v8a`, which is every module an Android app links,
the network backend included, then configures once
more with no NDK named, which exercises the newest-installed path. A web lane
on Ubuntu builds the Emscripten target ([Web.md](Web.md)) with emsdk at a
pinned release and runs its suite under node 26, for JSPI, and in the image's
headless Chrome, whose WebGPU there is its own SwiftShader adapter, every
windowed gallery demo included; a step
before the tests fails the lane when the page got no device, since the GPU
cases would otherwise self-skip, and the three `GPUTests` groups that fail on
SwiftShader alone (`Formats`, `PackedHalf`, `Intrinsics`) are excluded by
name. It is the one lane built `Debug`: the app entries fail on what
Emscripten's `ASSERTIONS` print, which an optimised web build leaves out. The
two Windows ARM64 lanes pass `-DEACP_BUILD_WEBVIEW=OFF`: the WebView example apps
run their npm installs inside configure, several times slower on the ARM
runners, and the x64 lanes cover the WebView2 backend; those run the
`WebViewCall` group once before ctest, so WebView2's first start on a fresh
runner (about 8 s) lands outside the timed entries. The clang-cl lanes
compile with the clang-cl inside Visual Studio (`VC\Tools\Llvm`, handed to
CMake as `CC` and `CXX`), not the image's standalone LLVM on `PATH`: an MSVC
STL newer than that LLVM refuses to compile (STL1000), and Visual Studio's own
is the one its STL was released against. The Windows lanes
build the two hot-reload examples in dev mode, as every RelWithDebInfo Ninja
build with `cl` or clang-cl does, and run `HotReloadEndToEnd`, which rebuilds
and reloads a module of its own through `eacp_add_hot_reload`; a CI build in
which that app came out static fails the configure rather than skip the
test. Every lane
configures with `EACP_CI_BUILD=ON` and `CMAKE_COMPILE_WARNING_AS_ERROR=ON`, so
a warning in any compiled target fails the lane — and the workflow sets
`EACP_SHADER_WARNINGS_AS_ERRORS=1` for every step, so a shader compiler's
warning fails it too, in the build-time shader tool and at run time alike
(`Lib/eacp/GPU/README.md`, "Compile messages") — and all but the web one
build `RelWithDebInfo`:
the tests run optimized code, as a shipped build does, while the link-time
optimization eacp's targets take under `Release` stays off — it roughly
tripled the macOS and MSVC build steps for a few seconds of test time. The
`NDEBUG`-only paths — the D3D12 debug layer, `Device::assertOwningThread`, the
Android JNI local-reference check — are exercised by a local Debug build, not by CI.

The Xcode generator's iOS build, `iOS Simulator (Xcode)`, runs on the nightly
schedule and a manual run of the workflow only, beside the Ninja one. It builds
every target without dSYMs and runs `VideoTests` in a simulator (`xcrun simctl
launch --console-pty`, which does not relay the exit code, so the step reads
the summary line). To run it for a branch: `gh workflow run build.yml --ref
<branch>`. The Ninja lane is the one to reproduce locally:

```bash
cmake -G Ninja -B build-ios -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphonesimulator \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DEACP_CI_BUILD=ON \
    -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build-ios
```

`.github/workflows/pages.yml` builds `web-gallery` `Release` with the web
lane's emsdk on a push to `main` or a manual run, and deploys `<build>/web/`
to GitHub Pages from `main` only.

Every lane of the build matrix, the web lane and the Ninja iOS lane compile through
[ccache](https://ccache.dev) (`hendrikmuhs/ccache-action`, which installs it
and keeps its directory in the Actions cache under one key per compiler and
architecture; the two Linux Clang lanes compile identical objects and share
one, and the web lane's sees `em++` as its compiler). A translation unit whose
preprocessed text, compiler and flags match an earlier run is restored rather
than compiled, which is every third-party object on every run — glslang, Miro,
NanoTest's generated registrations — and most of eacp's own on a change that
stays inside one module; under the unity build a batch misses as a whole when
any file in it changed. It runs in depend mode (`CCACHE_DEPEND`), hashing the
include files the compiler's own dependency output names rather than running
the preprocessor a second time, so a miss costs the compile and nothing more.
Each lane's cache is capped at 1 GB and trimmed after
the build to what that build touched, so the ten stay inside the repository's
10 GB. The web lane also caches what a build adds to Emscripten's own cache,
the `emdawnwebgpu` port's sources and its library, about 3 MB keyed on the
release; the rest of that cache is the sysroot the release ships prebuilt.
Two configure flags go with ccache: the Windows lanes pass
`-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded` (`/Z7`), because the default
`/Zi` writes one PDB per target that every translation unit appends to, which
no per-object cache can restore, and `EACP_PCH` stays off (see above). CPM's
sources are not cached: every dependency but glslang and the Vulkan trio is
pinned to `main`, and a cached checkout of a moving branch is never
re-fetched.

The Linux lanes install the packages listed in [Linux.md](Linux.md),
WebKitGTK 4.1 (`libwebkit2gtk-4.1-dev`) among them, so all three build the
WebView on its GTK backend. The `xdg-desktop-portal` it recommends is removed
again: outside a graphical session the runner's systemd activates it and it
never answers, and every GTK process — libdecor's GTK plugin in any Wayland
window, so the whole Weston step — waited out a 25 s D-Bus timeout per settings
call before its first window. Its groups need an X server even headless — the
helper opens one for its off-screen window — so they carry the ctest label
`webview-x11` and the `eacp-linux-display` lock: the plain test step and the
Weston step pass `-LE webview-x11`, and the Vulkan lane runs them in a step of
their own under Xvfb with `--no-tests=error`, so a backend that went missing
fails rather than passing empty, and with
`WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1`, which is set for that step and
nowhere else: Ubuntu restricts the unprivileged user namespaces WebKit's
bubblewrap sandbox needs. The `Dockerfile` reproduces the four steps — a
headless build, the suite under a headless Weston, the window and present
suites again under an Xvfb, and the WebView there:

```bash
docker run --rm -e EACP_HEADLESS=1 -e EACP_REQUIRE_GPU=1 -e EACP_VK_SOFTWARE=1 \
    -e EACP_REQUIRE_FONTS=1 -v "$PWD":/workspace eacp-ci-linux \
    ci-build -DEACP_UNITY_BUILD=OFF

docker run --rm -e EACP_REQUIRE_GPU=1 -e EACP_VK_SOFTWARE=1 -e EACP_REQUIRE_DISPLAY=1 \
    -e EACP_REQUIRE_FONTS=1 -v "$PWD":/workspace eacp-ci-linux \
    with-weston ctest --test-dir build-ci-linux --output-on-failure \
    -E '^(X11|EmbeddedView|NativeChildSurface)(/|$)' -LE webview-x11

docker run --rm -e EACP_REQUIRE_GPU=1 -e EACP_VK_SOFTWARE=1 -e EACP_REQUIRE_DISPLAY=1 \
    -v "$PWD":/workspace eacp-ci-linux \
    with-xvfb ctest --test-dir build-ci-linux --output-on-failure \
    -R '^(X11|EmbeddedView|NativeChildSurface|Present)(/|$)'

docker run --rm -e EACP_REQUIRE_DISPLAY=1 \
    -e WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1 -v "$PWD":/workspace eacp-ci-linux \
    with-xvfb ctest --test-dir build-ci-linux --output-on-failure \
    -L webview-x11 --no-tests=error
```

The WPE backend has a lane of its own, "Linux WebView", because the runners'
Ubuntu packages no WPE WebKit 2.0: it runs in a `debian:sid`
container, installs `Dockerfile.webview`'s packages (less the debugger),
builds the whole tree with GCC under the same CI configuration plus
`-DEACP_REQUIRE_WEBVIEW=ON -DEACP_LINUX_WEBVIEW_BACKEND=wpe`, so a WPE that
went missing fails the configure rather than dropping the module or falling
back to GTK, and runs the full suite once with
`EACP_HEADLESS=1`, `EACP_REQUIRE_FONTS=1`, `EACP_REQUIRE_GPU=1`,
`EACP_VK_SOFTWARE=1` and `WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1` —
bubblewrap cannot start in an unprivileged container. Then it runs the Linux
Clang Vulkan lane's Weston and Xvfb steps with the same filters plus
`WebViewPresent` in the Xvfb one, so the page reaching the swapchain is
checked on both window systems. It is also the lane that runs `VideoTests`
against a real OpenH264: sid's `libopenh264-8` is new enough, where the runners'
Ubuntu packages 2.4, so the other Linux lanes skip the tests that need it. It
compiles through ccache like the matrix,
under a key of its own. `Dockerfile.webview`'s `ci-build` reproduces it locally (see
[Linux.md](Linux.md), "WebView").

A ctest entry is a group, not a case: `Tests/CMakeLists.txt` sets
`NANO_TEST_GROUP_BY PREFIX`, so every case named `X11/...` runs in the one
process behind the entry `X11`, and a filter names the group, as `^X11$` does.
One case runs on its own through its binary, `X11WindowTests --test
X11/windowComesUpAtItsConfiguredSize`, and one group through `ctest -R '^X11$'`. The groups that
share a display or the clipboard take a `RESOURCE_LOCK` by group name, set in
the `TEST_INCLUDE_FILES` of their test directories.

A test too slow for every push carries the ctest label `nightly`, which
NanoTest gives it: a `nano::Tags::nightly()` tag on the case, or
`NIGHTLY_MATCHING "^(Mipmap|Formats)/"` on the suite's `nano_add_executable`,
a regex on the case name (see `Tests/GPU/CMakeLists.txt`). A cross build gets
no labels from NanoTest; on the web the suite's `EACP_WEB_NIGHTLY_GROUPS`
property (`*` for all) labels the per-group (or per-case) entries
`eacp_web_discover_tests` registers, and every web demo's
`<demo>Headless` entry is `nightly` unless the demo is in
`EACP_WEB_SMOKE_DEMOS` (`Tests/CMakeLists.txt`; `Docs/Web.md`). Pushes and pull
requests run every ctest step with
`-LE nightly`; the nightly schedule (03:00 UTC) and a manual run of the Build
workflow run everything, the iOS simulator's Video suite among it. `ctest -LE
nightly` runs what CI runs on a push, `ctest -L nightly` the rest. A stress
test that repeats to catch a rare race stays in the push run at a short size
and runs at full size when `EACP_TEST_FULL_STRESS=1`, which the nightly and
manual runs set: it asks `eacp::Testing::isFullStress()` or picks its count
with `stressSize(quick, full)` (`<eacp/TestSupport/Stress.h>`). Each lane's
job summary lists the entries that took over 2 s and over 5 s
(`Scripts/SlowTests.cmake`, reading `ctest --output-junit ctest-<run>.xml`);
`FAIL_SLOW_TESTS: 'ON'` in the workflow fails a lane on one over 5 s.

The environment variables those commands set — `EACP_VK_SOFTWARE`,
`EACP_REQUIRE_GPU`, `EACP_REQUIRE_DISPLAY`, `EACP_REQUIRE_FONTS`,
`EACP_HEADLESS` — are described in [Linux.md](Linux.md) and in the "Running
it" section of `Lib/eacp/GPU/README.md`.

On Windows, a session with no desktop compositor — a service, a CI runner, a
job started over ssh, which lands in session 0 — cannot create a
DirectComposition device (`E_ACCESSDENIED`). Nothing reaches the screen there,
but DirectWrite, Direct2D and `renderToImage` still work, and so do the tests
that use them; the ones that need on-screen composition self-skip.
`EACP_DCOMP_UNAVAILABLE=1` forces that state on a desktop that has a
compositor, which is how `NoCompositionTests` checks it on any machine.
