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

eacp is a cross-platform GUI/graphics framework written in modern C++20 with Objective-C++ interop. It provides abstractions for application lifecycle, graphics rendering, threading, GPU, and networking.

`README.md` is written for users of the library — interface, capabilities and
usage — and stays free of build-system and implementation detail. In-depth
docs live under `Docs/` (`Build.md` for options, dependencies, capability
variables and CI; `Linux.md` for the Linux backend; `Web.md` for the
WebAssembly target; `Toolbox.md` for the
Core reuse map; `HotReload.md` for
`Plugins::Reloadable`, `eacp_add_hot_reload` and the reload machinery under
them) and beside the modules
they describe (`Lib/eacp/GPU/README.md`, `Lib/eacp/ML/README.md`,
`Lib/eacp/UI/README.md`, `Lib/eacp/ExportList/README.md`). New
implementation-level documentation goes there, not in the README.

Platform coverage splits on whether a module draws, decided once in the
top-level `CMakeLists.txt` by seven capability variables that `Lib`, `Apps` and
`Tests` read instead of restating the platform test: `EACP_HAS_DRAW`
(`Graphics` — `EmbeddedView` with it, since embedding is a windowing feature
rather than a drawing one — and `Tests/Graphics`), `EACP_HAS_GPU` (`GPU`,
`GPUWidgets`, `Sprites`, `Apps/GPU`, `Apps/Plugins`), `EACP_HAS_TEXT` (`Text`, `UI`, `SVG` — whose
one renderer is `SVGComponent`, so the module has no Context half —
`Apps/UI` with `SVGDocument`, `Apps/SVG` and the GPU examples that draw
glyphs), `EACP_HAS_CONTEXT` (the
platform's own 2D tier — `Graphics::Context`, `Font`, `TextMetrics`,
`TextInput`, the retained `ShapeLayer`/`TextLayer` and their views, the image codecs — and so
`Apps/Graphics` and the GPU examples that paint a 2D overlay), `EACP_HAS_CAPTURE` (`Camera`,
`CameraView`, `Video`, `VideoView`, the last two additionally off on iOS and
Android),
`EACP_HAS_WEBVIEW` (the native `WebView`) and `EACP_HAS_COREML` (`eacp-ml`,
the Core ML runner, `MLTests` and `Apps/ML`). The first three are
`APPLE OR WIN32 OR LINUX OR ANDROID OR EMSCRIPTEN`, and stay
nested (`TEXT` implies `GPU` implies `DRAW`) because each gates a different
set of modules and a new port reaches them one at a time. The next three hang off
`EACP_HAS_DRAW`: `CONTEXT` is Apple/Windows-only, `CAPTURE`
is Apple, Windows and Android, and `WEBVIEW` is Apple and Windows plus desktop
Linux wherever pkg-config finds the WebKit `EACP_LINUX_WEBVIEW_BACKEND`
(`auto`, `gtk`, `wpe`) asks for — WebKitGTK 4.1 (`CMake/FindWebKitGTK.cmake`)
in the `eacp-webkit-helper` process, which `auto` takes when it is there, or
WPE WebKit 2.0 (`CMake/FindWPE.cmake`) in process; both soft,
`-DEACP_REQUIRE_WEBVIEW=ON` makes a missing one fatal, and `Docs/Linux.md`,
"WebView", is the account), so on Apple and Windows the first six are
simply what `EACP_HAS_DRAW` alone used to decide; `EACP_HAS_COREML` hangs
off `EACP_HAS_GPU` and is Apple-only, and is a PUBLIC define on `eacp-ml`.
Of the seven only `EACP_HAS_DRAW`, `EACP_HAS_GPU` and `EACP_HAS_TEXT` are on
for the web (Emscripten) so far: a window there is a `<canvas>`, the GPU is
WebGPU and text is Linux's FreeType rasterizer over fonts the build embeds (see
"The Web Target").
Two more capability variables in the same block decide what the host can run
rather than what it draws, both on everywhere but the web: `EACP_HAS_THREADS`
(threads a body runs on; code asks its compile-time twin
`Platform::hasThreads()`) and `EACP_HAS_SOCKETS` (sockets of eacp's own: the
HTTP and WebSocket servers, TCP, IPC, `eacp-network-json` and the HTTP/IPC RPC
transports; a PUBLIC define on `eacp-network` the `Network.h` umbrella reads).
`Network`'s client half is gated by none of them: it builds everywhere — the HTTP client is
NSURLSession on Apple, WinHTTP on Windows, libcurl on Linux, Java's
`HttpURLConnection` and sockets through JNI on Android and the runtime's
`fetch()` on the web — and the WebView page
bridge over its RPC, `eacp-ui-network` and their tests build with it.
`Core` and `Network` build everywhere, Linux and the web included, and so do four
device-free pieces of the gated modules: `eacp-gpu-codegen`, the shader EDSL
and the MSL/HLSL/GLSL emitters (`GPUCodegenTests`); `eacp-cpu-compute`, an
interpreter that runs the same compute kernels on the CPU with no device
(`CpuComputeTests`, `CpuComputeBench`), which `GPUCodegenTests` and `GPUTests`
also link so their compute cases carry a CPU half that never self-skips —
every lane, the driverless Linux ones included, checks a kernel's numbers, and
one with a device cross-checks the emitted kernel against the interpreter;
`eacp-webview-bridge`, the page bridge over a `ScriptHost` (`ScriptHostTests`);
and `eacp-ml-graph`, the graph builder and the MIL/protobuf/blob writers
(`MLGraphTests`). `eacp-spirv` (`GPU/Spirv/`)
wraps glslang as a GLSL-to-SPIR-V compiler (`SpirvTests`); it is built on
Linux only by default (`EACP_BUILD_SPIRV`), because only the Vulkan backend
ships it, and macOS and Windows can opt in. Where it is built, every GLSL
source the codegen tests emit — and every hand-written GLSL twin in `GPUTests`,
the `.glsl` beside each shader's `.metal`, `.hlsl` and `.wgsl` under
`Tests/GPU/Shaders/<suite>/` (embedded by `eacp_embed_test_shaders`, read
through `Common.h`'s `nativeShaderSource("<suite>/<name>")`) — is compiled by glslang inside the suite, so an emitter regression fails on every
Linux CI lane, the two with no Vulkan device included, rather than only as a
wrong pixel on the lane that has a device. See the table in `Docs/Build.md`. CI
builds and tests macOS, Windows (x64 and ARM64, MSVC and clang-cl) and Linux
(GCC, Clang, and a Clang lane that runs the Vulkan backend on Mesa's lavapipe,
with the tests inside a headless Weston session and then the window and present
ones again inside an Xvfb, so windows and swapchains are real on both window
systems; all three Linux lanes build the whole graphics stack and the
WebKitGTK WebView and install the stock font packages so the text suites
resolve rather than skip, and only the third has a driver, a compositor and an
X server to run the GPU, window and WebView tests on — the WebView's
`webview-x11`-labelled groups in an Xvfb step of their own, the only place
`WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1` is set — plus a fourth, "Linux
WebView", in a Debian sid container with WPE WebKit, which configures with
`-DEACP_REQUIRE_WEBVIEW=ON -DEACP_LINUX_WEBVIEW_BACKEND=wpe` and runs the whole
suite headless with WebKit's sandbox off, then the Vulkan lane's Weston and
Xvfb steps on lavapipe, `WebViewPresent` among them), and builds iOS for the simulator and HelloGPU and HelloNetwork
for Android (arm64-v8a, an NDK installed with `sdkmanager`). The Windows ARM64
lanes configure with `-DEACP_BUILD_WEBVIEW=OFF`, because the WebView example
apps' npm installs run inside configure and are several times slower on the
ARM runners; the x64 lanes cover WebView2. A web lane on Ubuntu builds the
Emscripten target `Debug` (emsdk pinned, node 26 for JSPI) and runs its suite
under node and in headless Chrome on its SwiftShader WebGPU adapter, failing
when the page gets no device and excluding by name the three `GPUTests`
groups that fail on SwiftShader alone (`Formats`, `PackedHalf`,
`Intrinsics`).

Dependencies are fetched by CPM at configure time — `ea_data_structures`, `Miro`,
`ResEmbed`, `ESIMD` (`eyalamirmusic/ESIMD`, `CMake/FindESIMD.cmake`: the
portable SIMD kernels — namespace `esimd`, `<ESIMD/ESIMD.h>` — that
`Graphics`' image operations and `Camera`'s frame conversion run through; it
was `Lib/eacp/SIMD` until it became a repo of its own so other projects can
take it without eacp, its tests live there, and
`-DCPM_ESIMD_SOURCE=$HOME/Code/ESIMD` builds against a local checkout) and,
behind `EACP_BUILD_SPIRV` and so on Linux only by default,
`glslang`; a Linux build adds
`Vulkan-Headers`, `volk` and `VulkanMemoryAllocator` (`CMake/FindVulkanBackend.cmake`,
one `eacp-vulkan` target, fetched on no other platform) and `stb`
(`CMake/FindStb.cmake`, the header-only `eacp-stb` target behind the Linux
image codec). Plus libcurl on Linux,
which backs the HTTP client there, and — on Linux, where none of them are
optional — three pkg-config groups: the Wayland client library,
`wayland-protocols` with `wayland-scanner`, xkbcommon and libdecor (`CMake/FindWayland.cmake`, one
`eacp-wayland` target holding the generated protocol code), xcb with
`xcb-xkb`, `xkbcommon-x11`, `xcb-randr`, `xcb-xfixes`, `xcb-cursor`,
`xcb-icccm` and `xcb-xinput` for the X11 backend
(`CMake/FindX11Backend.cmake`, one `eacp-x11`
target; no Xlib symbol anywhere), and FreeType, HarfBuzz and fontconfig for the
glyph rasterizer (`CMake/FindLinuxText.cmake`, one `eacp-linux-text` target).
One optional group beside them, for the `WebView`, left out with a `STATUS`
line where it is missing: WebKitGTK 4.1 (`webkit2gtk-4.1` 2.40+,
`libwebkit2gtk-4.1-dev` on Debian/Ubuntu and in the `Dockerfile`;
`CMake/FindWebKitGTK.cmake`, one `eacp-webkitgtk` target that only
`eacp-webkit-helper` and its engine link, so GTK enters no eacp library or
app) or WPE WebKit 2.0 (`wpe-webkit-2.0` 2.50+ and `wpe-platform-2.0`,
`libwpewebkit-2.0-dev` on Debian; `CMake/FindWPE.cmake`, one `eacp-wpe` target
that `eacp-webview` links PRIVATE on that backend); `Dockerfile.webview` is a
Debian image with WPE, which Ubuntu does not ship. Nothing links `libvulkan`: `volkInitialize()`
opens it by name at runtime, so a machine with no driver builds the same binary
and reports `Device::isValid()` false. A web build fetches nothing; it needs
Emscripten (which downloads its `emdawnwebgpu`, `freetype`, `harfbuzz` and
`zlib` ports on first use) and node installed.

Two dependencies are carried in the tree instead. One is `ThirdParty/miniz`,
the amalgamated miniz 3.1.2 pair beside its MIT license, built as its own C
target so it never joins a unity build and its warnings are silenced. Only
`eacp-core` links it, PRIVATE, and only `Utils/Zip.cpp` includes its header,
so the whole of it is reached through `eacp::Zip`. To update it, replace the
files under `ThirdParty/miniz` and the version in its README. The other,
`ThirdParty/fmt`, is carried the same way: fmt 12.2.0's `include/fmt` headers
and `src/format.cc` alone, unmodified, beside its MIT license, built as its
own static C++ target with its warnings silenced. `eacp-core` links it
PRIVATE, so no eacp header may include it, and exactly one file does:
`Utils/Format.cpp`, behind `Strings::format` (`Utils/Format.h`, a
type-erased bridge every module — and `LOGF` — formats through). fmt's
`base.h` requires `/utf-8` on MSVC of every translation unit that includes it,
so the fmt target sets it PRIVATE and `eacp-core` sets it on `Format.cpp`
alone. To update it, replace those files and the version in its README.

Android (API `EACP_ANDROID_MIN_SDK`+, Vulkan 1.1) is Linux without Wayland: CMake's
`ANDROID` is checked before `UNIX`, per-platform files are `Thing-Android.cpp`,
the app is a NativeActivity shared library with its ordinary `main()`
(`Window/AndroidMain-Android.c`), and text is `Text/GlyphRasterizer-Android.cpp`
over `android.graphics` through JNI, as are the image codecs
(`Image/Image-Android.cpp`), which Android has without `EACP_HAS_CONTEXT`. `Platform::isLinux()` is desktop Linux
alone; the sites that mean the Vulkan backend and its GLSL ask
`isLinuxFamily()`, and the font defaults are Android's own
`sans-serif` and `monospace`. Keys go through `Graphics/Keyboard-Android.cpp`,
an `AKEYCODE_*` table both ways (Back is `KeyCode::Back`), the text a key types
from Java's `KeyEvent`, and the polled `Keyboard` state answered from the key
events the window has seen. Focusing a view with `wantsTextInput` (a
`ComponentHost` sets it from its focused component) shows the soft keyboard
through `WindowInsetsController`, and focusing one without it hides it. A
finger's `TouchEvent` carries its contact radius in points and a `tapCount`
for quick taps in one spot; a mouse's motion with no button down is hover
(`mouseMoved`/`mouseExited`) and its wheel is `mouseWheel`. The HTTP client is `Http-Android.cpp` over
`java.net.HttpURLConnection` (the platform's TLS, certificate store, proxy and
network security config; a watchdog makes `Request::timeout` a total deadline,
as on WinHTTP) and `WebSocket-Android.cpp` is `java.net.Socket`, under an
`SSLSocketFactory` for `wss://`, carrying `Protocol.h`'s own framing; the rest
of `Network` is the POSIX files desktop Linux uses, and there is no libcurl.
Every manifest asks for `INTERNET`, and `EACP_ANDROID_CLEARTEXT_TRAFFIC`
(default `OFF`, `CMake/Android.cmake`) is its `usesCleartextTraffic`, which
governs `http://` and `ws://` to any host, loopback included;
`Apps/Android/HelloNetwork` runs the client, server, download, timeout,
`OnlineResource` and WebSocket paths and turns green when all pass, red
otherwise. `Camera` is `Camera/Camera-Android.cpp`, camera2ndk feeding an
`AImageReader` whose YUV_420_888 is packed to tight NV12 on the reader's thread
(BT.601 full range, `chromaPlane()` after the luma, no zero-copy, so
`acquireLatestPixelBuffer` is null and `CameraView` uploads it as R8 luma and
RG8 chroma through `SpriteRenderer::drawNv12Quad`), with `rotationDegrees`
taken camera2's way from `ACAMERA_SENSOR_ORIENTATION` and `Display.getRotation()`
and `nativeSession()` the `ACameraCaptureSession*`; `Video` and `VideoView`
have no decoder or encoder there yet. The camera is a runtime permission:
`Core/Android/Permissions-Android.h` is `Android::hasPermission` and
`requestPermission`, which asks through `Jni::activity` (set by
`Jni::setActivity`, a new local ref each call), keeps one system request in
flight and queues the rest, and, since a NativeActivity is never handed
`onRequestPermissionsResult`, reads the permission back when the activity
resumes after the dialog (`Window-Android.cpp` calls
`Detail::permissionsActivityPaused`/`Resumed`) and answers once on the main
thread; `permissionStatus()` is `Granted` or `Denied`, never `NotDetermined`,
and `start()` without it returns false. The manifest side is `eacp_add_app`'s
`PERMISSIONS` (`CAMERA` is `android.permission.CAMERA`, a dotted name is taken
as written, and `CAMERA` adds an optional `android.hardware.camera.any`
`uses-feature`), which is how `Apps/Camera/CameraViewDemo` builds for Android.
Tests compile for Android but nothing runs them there. `main()`
runs once per activity: Android destroys and recreates one for a configuration
change the manifest does not claim and when it reclaims a stopped app, and the
recreated activity calls
`android_main` again on a new thread in the same process, so the loop, the
device and the app's statics all run a second time; only a `main()` that
returns on its own ends the process. A debug build takes environment
variables from the launch intent's string extras and from
`debug.<package>.env`; a release build takes none.
`Core` has Android files of its own where desktop Linux's would be wrong:
`Clipboard-Android.cpp` is `ClipboardManager` (text only, no backend hook),
`App-Android.cpp` opens a URL with an `ACTION_VIEW` intent and has no file
pickers, and `Files-Android.cpp` takes the program from the app's own `.so`
rather than `/proc/self/exe` (`app_process64`), with no resources directory
since assets live in the APK; `FilePath`'s data and cache roots are
`getFilesDir()` and `getCacheDir()`. The application `Context` they need is
`Jni::applicationContext()` (see `Docs/Build.md`).
`eacp_add_app` builds an example as an
executable, or on Android as the shared library NativeActivity loads, with
`BUNDLE_ID`, `DISPLAY_NAME`, `VERSION`, `VERSION_CODE`, `ICON`,
`ORIENTATION` (`portrait` or `landscape`, applied on iOS and Android),
`PERMISSIONS` (Android's manifest permissions) and `DESCRIPTION` (one line,
the target's `EACP_APP_DESCRIPTION`, which the web page and gallery show); on the web
it is also the app's `eacp_web_executable`, given `NESTED_PUMP`, `CONSOLE`
and `COMPANION`, which nothing else reads, so no example has a web branch. The
prerequisites are Android Studio with an NDK (the SDK Manager installs it),
CMake and Ninja; eacp installs nothing and packages nothing itself. `cmake -G Ninja -B
build-android -DCMAKE_SYSTEM_NAME=Android`, as `-DCMAKE_SYSTEM_NAME=iOS` is
for iOS, configures: with no toolchain file given, the top-level
`CMakeLists.txt` takes `CMake/AndroidToolchain.cmake`, which takes the
`EACP_ANDROID_NDK_VERSION` an app locks to, else the NDK `$ANDROID_NDK_HOME`
names, else the newest NDK in Studio's SDK (or `$ANDROID_HOME`), and includes its own
`android.toolchain.cmake` for `arm64-v8a` at `EACP_ANDROID_MIN_SDK` unless
`-DANDROID_ABI`/`-DANDROID_PLATFORM` say otherwise, while an explicit
`-DCMAKE_TOOLCHAIN_FILE` is used as given. That configure also writes a Gradle
project for Android Studio into `<build>/AndroidStudio`
(`EACP_ANDROID_STUDIO_DIR` moves it, `-DEACP_ANDROID_STUDIO=OFF` skips it), as
`-G Xcode` writes an Xcode one (`CMake/Android.cmake`, templates and the
Gradle wrapper in `CMake/Android/`): one module per `eacp_add_app` whose
`externalNativeBuild` runs this `CMakeLists.txt` for that target per ABI in
`EACP_ANDROID_ABIS`, given every non-internal `EACP_*` and `CPM_*` cache
variable of the generating configure, with `ndkVersion` the NDK the configure
compiled with and the same SDK (`$ANDROID_HOME`, `$ANDROID_SDK_ROOT`, else
Studio's), found once. `CMake/AndroidVersions.cmake` pins `minSdk`
(`EACP_ANDROID_MIN_SDK`, eacp's floor and the app's decision) and `targetSdk`
(`EACP_ANDROID_TARGET_SDK`); `compileSdk` (`EACP_ANDROID_COMPILE_SDK`) floats
to the newest platform installed, falling back to `targetSdk` with a warning
and failing below it; the Android Gradle Plugin and Gradle are a tested pair
an app may raise. Building, installing, running, debugging,
signing and the App Bundle for Google Play are all Gradle's and Studio's;
nothing in eacp makes an APK. `Apps/Android/README.md` is the step-by-step
guide.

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

- `EACP_UNITY_BUILD` (default `OFF`): compiles eacp libraries as CMake unity
  builds for faster full-project compilation. It is off by default precisely
  because a unity build collapses the per-file entries in
  `compile_commands.json` that LSP tooling reads; Claude must keep it off, and
  pass `-DEACP_UNITY_BUILD=OFF` explicitly so a cached `ON` in an existing build
  directory does not survive a reconfigure.

```bash
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF
```

- `EACP_UNITY_BUILD_TESTS` (default `OFF`): the same for the test executables
  under `Tests/`, whose many small sources are where a unity build saves the
  most — a clean build of the tests takes about a third of the CPU time with
  it. Off by default for the same LSP reason, and Claude keeps it off for
  normal work. Because a unity batch is one translation unit, every file-local
  name in a test source — the helpers in its anonymous namespace, its
  `using` aliases, its `t…` registrations — must be unique within its target:
  shared helpers go in the directory's `Common.h` (or a header beside it), and
  a file whose helpers would collide wraps its body in a namespace named after
  it (`namespace MipmapTests`, with an `EACP_SHADER_VALUE` outside it naming
  the type qualified). Platform-only sources (`-Linux`, `-Windows`, `-Android`,
  `-iOS`) are unity-built on their own CI lanes, so keep the rule there too.
  Batch size 0 puts each target in one translation unit and so shows every
  collision at once:

```bash
cmake -G Ninja -B build-unity -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
      -DEACP_UNITY_BUILD_TESTS=ON -DCMAKE_UNITY_BUILD_BATCH_SIZE=0
```

- `EACP_CI_BUILD` (default `OFF`): the single switch CI passes to reproduce the
  exact CI configuration locally. It force-enables the unity-build flag of every
  project that exposes one — `EACP_UNITY_BUILD`, `EACP_UNITY_BUILD_TESTS`,
  `MIRO_UNITY_BUILD` and `ESIMD_UNITY_BUILD`. Because
  it turns unity on, it is for reproducing CI, not for LSP-backed development —
  Claude should keep using `-DEACP_UNITY_BUILD=OFF` for normal work.

```bash
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo -DEACP_CI_BUILD=ON
```

- `EACP_PCH` (default `OFF`): shares one precompiled header — the STL — across
  every eacp target, which is worth roughly a third of the compile time of a
  typical translation unit. It holds no eacp header on purpose, but editing
  `CMake/Pch.h` still rebuilds the project, so it is off for normal work. CI
  leaves it off too: every lane compiles through ccache, which cannot cache
  MSVC's precompiled headers, and a cache hit saves the whole compile where the
  image saved a third (`Docs/Build.md`, "CI").

  `<windows.h>` is deliberately **not** in it. CMake builds a PCH with `/FI`, so
  the payload is force-included into every translation unit, and windows.h
  brings two dozen macros with it — `near` and `far` among them, which are
  lowercase and so collide with ordinary member names. Measured: it saves a
  portable TU nothing (475ms against an STL-only image, 478ms with windows.h
  added, 692ms with no image), and costs the `*-Windows.cpp` TUs that do want it
  a flat ~68ms each to parse it through `WinInclude.h` instead.

```bash
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
      -DEACP_PCH=ON
```

- `EACP_VERBOSE_CONFIGURE` (default `OFF`): prints the configure detail a clean
  configure leaves out — the FetchContent population of the `DOWNLOAD_ONLY`
  Vulkan sources, the pkg-config and `find_package` probes and the `check_*`
  results under them. CPM's own line per package is not part of that and prints
  either way: it names the source, the tag, and any local override, which is
  the one thing worth reading. `CMake/ConfigureLog.cmake` is the whole of it:
  it raises `CMAKE_MESSAGE_LOG_LEVEL` to `VERBOSE` and drops the `QUIET` it
  otherwise hands the finders. Warnings and errors sit above the log level, so
  nothing this hides is something that went wrong.

```bash
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
      -DEACP_VERBOSE_CONFIGURE=ON
```

- `EACP_BUILD_SPIRV` (default `ON` on Linux, `OFF` elsewhere): builds
  `eacp-spirv`, fetching glslang via CPM (a shallow ~75 MB checkout, about 5 s
  of build on a laptop, a minute on a 4-core CI runner). It is on where
  something ships it — the Vulkan backend has no shader compiler in the OS —
  and off on macOS and Windows, whose backends compile their own dialects, so
  those builds skip the fetch. Passing `ON` there builds the compiler and turns
  the GLSL compile checks in `GPUCodegenTests`, `GPUTests` and `UITests` back
  on, which is how to check the emitter locally on a Mac. Consumers test
  `if (TARGET eacp-spirv)`.

- `EACP_WEBVIEW_DEV` (default `OFF`): skips the Vite production build and
  resource embedding for webview apps. The UI is served from the Vite dev
  server instead (`npm run dev` in the app's `web/` dir); the runtime already
  prefers a reachable dev server (`Options::Embedded::preferDevServer`).
  Schema codegen still emits TS into `web/src/generated` on every app build.

```bash
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
      -DEACP_WEBVIEW_DEV=ON
```

- `EACP_HOT_RELOAD` (default `OFF`): dev or static mode for every app wired
  with `eacp_add_hot_reload` that passes no `HOT_RELOAD` of its own (both
  in-tree examples pass `ON`; iOS, Android and the web are always static, and
  Windows is static under any generator but Ninja, since its dev mode links
  the app with an export list of its whole closure, `eacp_add_export_list`,
  and in Release unless `-DEACP_HOT_RELOAD=ON` turns link-time optimisation
  off).
  `eacp_add_hot_reload(<app> <library> SOURCES ...)` creates the library: a
  static one linked into the app in static mode, a module the app loads in
  dev mode, whose own links are routed to the app and reach it compile-only.
  An app lists its reloadable functions once with `EACP_RELOADABLE` and
  reaches them by type through `Plugins::Reloadable` (`create<T>()`,
  `function<F>()`; `Core/Plugins/Reloadable.h`, included directly, never
  through `Core.h`); `Docs/HotReload.md` is the whole account — the CMake,
  the module rules, ownership, failure handling and the layers underneath.

```bash
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
      -DEACP_HOT_RELOAD=ON
```

- `EACP_PRECOMPILE_SHADERS` (default `ON`): every app wired with
  `eacp_add_precompiled_shaders(<app> SOURCES ...)`
  (`CMake/PrecompiledShaders.cmake`) gets an `<app>-shaders` host tool built
  from its sources, each listing shaders in a self-registering
  `EACP_SHADER_SET() { visit<MyShader>(); }`, run at build time into
  `<app>-PrecompiledShaders/` and embedded under `EacpShaders`, so its
  `ShaderLibrary`s load blobs instead of compiling source. `OFF`, a
  cross-compile (iOS, Android, for now) or a host with no compiler for any
  backend leaves the app compiling at run time, with a `STATUS` line saying
  so. The backend is the platform's own (`metal` on Apple, `dxbc` on Windows,
  `spirv` on Linux) unless the call passes `BACKENDS`;
  `EACP_PRECOMPILE_SHADER_BACKENDS` (default empty) overrides every call, and
  a requested backend the host cannot compile is dropped with a `STATUS` line.
  Metal needs Xcode's Metal Toolchain component (`xcrun -sdk macosx metal
  --version` must run; `xcodebuild -downloadComponent MetalToolchain`), probed
  once per build directory into `EACP_METAL_TOOLCHAIN_FOUND`; SPIR-V needs
  `eacp-spirv`. A successful run deletes the blobs its manifest no longer
  lists. `Apps/GPU/RotatingTriangle` and `Apps/GPU/Compute` use it;
  "Compiling shaders at build time" in `Lib/eacp/GPU/README.md` is the account.

### Local Miro source

Miro is fetched via CPM from `eyalamirmusic/Miro` by default. To work against a
local Miro checkout (e.g. while co-developing both repos), pass
`-DCPM_Miro_SOURCE=$HOME/Code/Miro` at configure time. CPM honours
`CPM_<Name>_SOURCE` automatically and uses the local path instead of the GitHub
fetch.

```bash
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
      -DCPM_Miro_SOURCE=$HOME/Code/Miro
```

Use `$HOME` (not `~`). CMake does not expand `~`, and shell tilde expansion is
suppressed inside quotes — `-DCPM_Miro_SOURCE="~/Code/Miro"` will silently
configure against a non-existent path and fail later with errors like
`Unknown CMake command "miro_add_type_export"`.

## The Linux Backend

Linux draws through Wayland or X11, Vulkan and FreeType, and it is on wherever
the graphics modules are — `EACP_HAS_DRAW`, `EACP_HAS_GPU` and `EACP_HAS_TEXT`
are true there exactly as they are on Apple and Windows. `EACP_HAS_CONTEXT` is
not: there is no 2D backend.

`eacp-graphics` is split along a window-system seam, and both backends are
compiled into every copy: which one a window gets is a runtime decision, not a
build one. The neutral half: `Window/LinuxWindowSystem-Linux.{h,cpp}` decides
the preferred backend once per copy (`EACP_WINDOW_SYSTEM=wayland|x11`
overrides; else a plugin copy — `Platform::isDLL()` — takes X11, a standalone
app takes Wayland when a compositor answers and X11 otherwise;
`EACP_HEADLESS=1` gives none) and answers the process-wide questions with no
window to hang off — the primary output's frame, scale and refresh for
`Display-Linux.cpp` and `DisplayLink-Linux.cpp`, the seat behind `linuxSeat()`,
and clipboard installation for the preferred backend alone. `Window-Linux.cpp`
is option handling plus a `makeWindowNative()` switch on that preference between
`WaylandWindowNative`, `X11WindowNative` and an explicit headless native
(`Window/HeadlessWindow-Linux.cpp`, which is also what a preferred backend that
cannot connect falls back to); each implements `LinuxWindowNative` and holds a
`LinuxWindowState` beside it (`Window/LinuxWindowNative-Linux.{h,cpp}`: the
option-derived state and the behaviour no window system decides — constraints,
`resizeTo`, activation, `closeRequested`). A native is that interface *and* its
window system's `LinuxWindowSurface` (`Window/LinuxWindowSurface-Linux.h`:
content view, size, scale, mapped, focus and connection-lost callbacks, a
`NativeSurfaceHandle`, and the window's `ViewSurfaceBackend`), which is why the
interface does not derive from the surface. `View-Linux.cpp` keeps the per-view
records, the sync on bounds/visibility/add/remove, deferred repaint and
origin-in-window, and asks the window's `ViewSurfaceBackend`
(`View/ViewSurfaceBackend-Linux.h`) for a `ViewSurfaceNative` child that
knows only how to apply geometry and request a frame; `ViewSurface` in
`View-Linux.h` carries a tagged `NativeSurfaceHandle` (`Kind::None|Wayland|X11`,
connection, surface, window id) instead of Wayland pointers.
`Window/LinuxInput-Linux.{h,cpp}` holds the input state machines that are not
protocol — xkbcommon keymap/state and the UTF-8 for a key, key repeat, and,
through the portable `Window/PointerTrackers.{h,cpp}` the web shares, click
counting and double-click slop, held button and drag origin, wheel
accumulation, cursor shape — `Window/LinuxSeat-Linux.h` the seat interface both
`WaylandInput` and `X11Input` implement (polled key state, modifiers, keyboard
focus, the pointer's window and position, cursor refresh), so
`Graphics/Keyboard-Linux.cpp` and the pointer questions a view asks go through
`linuxSeat()` and include no Wayland header, and `Graphics/Keyboard-Linux.h` the
evdev-to-`KeyCode` table (`linuxKeyCodeFromEvdev`; X11 keycodes are evdev + 8,
so one table serves both backends).

The Wayland half is one process-wide connection
(`Window/WaylandDisplay-Linux.cpp`: registry, outputs, libdecor context, the
surface-to-window map, and the loop source that pumps it through
`Threads::addLoopSource` with a pre-poll flush), a native that is a
`wl_surface` under a libdecor frame with a viewport-stretched shm buffer behind
the content (`Window/WaylandWindow-Linux.cpp`; maximise and full screen are
libdecor requests whose state comes back in the configure, a full screen asked
for before the frame exists is set on it before the map, and a configure with
no size goes back to the last floating size, which is what un-maximising and
leaving full screen restore; a maximised configure the size constraint would
change is left unanswered and undone with `unset_maximized`, since xdg-shell
holds a maximised window to its size exactly, and `toggleMaximize` asks for
nothing on a window with an aspect ratio or a fixed size), a `wl_subsurface`
per presenting
view (`View/WaylandViewSurface-Linux.cpp`, the Wayland `ViewSurfaceBackend`),
seat protocol glue feeding the shared state machines with pointer-constraints
for mouse lock (`Window/WaylandInput-Linux.cpp`), the clipboard as a
`wl_data_device` on the seat (`Window/WaylandClipboard-Linux.cpp`, installed
into `Core`'s `Clipboard` through the backend hook in
`Core/App/Clipboard-Linux.h` so `eacp-core` links no Wayland; a copy needs
keyboard focus on one of our windows), a compositor disconnect that fires
`onLost` on every view surface and leaves the process headless, the PNG/JPEG
codec (`Image/Image-Linux.cpp` over stb_image and stb_image_write, linked
PRIVATE and kept out of the unity batches), and stubs for the tray and system
appearance. The menu bar is drawn in the window (`Docs/Linux.md`, "Menu bar"):
`Menu/Menu-Linux.cpp` keeps the window half — the bar's view as a second root
bound beside the content (`LinuxWindowSurface::menuBarView`), the content laid
out `contentTop` lower with every app-facing size leaving the bar out, pointer
routing between the two roots, and the shortcuts run from
`LinuxWindowSurface::keyFilter` ahead of the focused view with command as
Ctrl — and `eacp-ui` registers the presenter that draws it
(`UI/Widgets/MenuBarPresenter-Linux.cpp`, kept in every link by
`--undefined=eacpUILinuxMenuBar`).

The X11 half is its twin, on xcb with no Xlib symbol anywhere.
`Window/X11Connection-Linux.{h,cpp}` is one connection per copy, opened lazily
and deliberately *not* gated on the preference — stage 3's `EmbeddedView` is
X11 whichever backend a toplevel prefers: the atoms interned in one batch, XKB
through `xkbcommon-x11`, RandR for the primary output (the root's live geometry
and no refresh where there is no mode, as on Xvfb) with
`XCB_RANDR_NOTIFY_MASK_SCREEN_CHANGE|CRTC_CHANGE|OUTPUT_CHANGE` selected on the
root so a screen resize or a mode change drops that cached output, reads it
again and re-rates the frame pacer, XFixes, an `xcb-cursor` context,
`PROPERTY_CHANGE` on the root for the `RESOURCE_MANAGER` that carries the
display's scale and cursor theme,
the id-to-target map that routes an event to its toplevel and, where the id is
a view's child window, to the view beside it, and the loop source whose
`prepare` drains `xcb_poll_for_queued_event` — the events Mesa's WSI pulled off
the socket it shares with us — before flushing. `xcb_connection_has_error`
after either step is connection loss, and fires `onConnectionLost` on every
window once. `Window/X11Window-Linux.cpp` is the toplevel:
`WM_PROTOCOLS`/`WM_DELETE_WINDOW`, `_NET_WM_NAME` with `WM_NAME` under it, a
`WM_CLASS` of `eacp`, `_NET_WM_PID`, `WM_NORMAL_HINTS` (minimum size, a fixed
size when not resizable, aspect), `_MOTIF_WM_HINTS` for borderless, a
`_NET_WM_STATE` toggle for maximise, an add or remove of
`_NET_WM_STATE_FULLSCREEN` for full screen (sent again at the `MapNotify`,
since a window manager ignores it for a window it does not manage yet, and
read back, with the maximise, from the `_NET_WM_STATE` the window manager
writes — so under a bare Xvfb nothing grants it) and `WM_CHANGE_STATE` for
iconify, `mapped`
taken from the `MapNotify` rather than from the request, `ConfigureNotify` into
a resize and a real `onMoved` through `xcb_translate_coordinates` — positions
are real here, unlike Wayland — and `FocusIn`/`FocusOut` into activation. The
scale of a toplevel is `Xft.dpi` over 96, read from the root's
`RESOURCE_MANAGER` and kept as a fraction rather than rounded to a whole factor
(Qt's rule, not GTK's), so 144 is 1.5; the server measures a toplevel in pixels
and everything above the native in points, and `X11Window-Linux.cpp` converts
and rounds once at that crossing — the window's size and position on the way
out, the `ConfigureNotify` and the translated position on the way back,
`WM_NORMAL_HINTS` in pixels, and `Display` halved into points with the scale
reported as its `backingScale`. A `PropertyNotify` for `RESOURCE_MANAGER` re-reads
it and tells every toplevel, which keeps the point size it was laid out at,
asks the server for the pixels that size now needs and fires
`backingScaleChanged` down its content tree — the Wayland scale change exactly.
An `EmbeddedView`'s scale is still only what `setPixelsPerPoint` said.
`View/X11ViewSurface-Linux.cpp` makes a presenting view an `xcb_create_window`
child of the toplevel selecting `EXPOSURE` only, so pointer and key events
propagate up to the toplevel already in its coordinates, and paces frames from
a process-wide `X11FramePacer` — a `Threads::Timer` at the RandR mode's rate,
60 Hz where there is none, rebuilt at the new rate when a RandR change moves it
(a `Timer`'s interval is fixed at construction), dropped as soon as nothing is
armed, so no pacing thread outlives the last presenting view —
firing `onFrameDone` where Wayland has `wl_surface.frame`: a pacer, not a
compositor signal. `Window/X11Input-Linux.cpp` feeds the
pointer and key events into the shared state machines, with the keymap taken
from the server (`xkb_x11_keymap_new_from_device`) and kept current through the
XKB state, map and new-keyboard events, so layouts and dead keys behave as they
do on Wayland. Repeat is the server's own — detectable auto-repeat is asked for
and a press of an already-pressed key is marked `isRepeat`, so `KeyRepeat` is
not used here — the cursor is `xcb_cursor_load_cursor` over the shared
`linuxCursorNames` applied to the toplevel, and a `ButtonPress` in an unfocused
mapped window takes focus with `xcb_set_input_focus`. Focus on a window inside
a toplevel (a `NativeChildSurface`'s client) is not the toplevel's keyboard:
a `FocusOut` of detail `Inferior` and a `FocusIn` of detail `Virtual` or
`NonlinearVirtual` both leave the toplevel unfocused, so a click in it takes
the keys back from the client. The pointer half is
XInput 2 where the server has 2.1 or better: `X11Connection` negotiates it once
(`EACP_X11_NO_XI2=1` refuses it), a window of ours selects
`XI_ButtonPress/Release/Motion/Enter/Leave` for `XIAllMasterDevices` and leaves
the core pointer bits out of its own mask — the union the two would otherwise
form is a press delivered twice on some servers — and every
`XCB_GE_GENERIC` with the extension's opcode goes straight to the seat, which
is the only thing that knows what a valuator means. Scrolling is then a
valuator rather than buttons 4–7: `xcb_input_xi_query_device` is read for each
device's `ScrollClass` and read again on `XI_DeviceChanged`/`XI_Hierarchy`, a
per-axis last value makes each report a difference (the first after a change is
a baseline and scrolls nothing), the difference over the class's increment is
clicks, and the buttons 4–7 the server emulates beside it carry
`XIPointerEmulated` and are dropped. X11 measures scroll in clicks and never in
pixels, so a frame is always lines — fractional ones from a trackpad — and
`preciseScrolling` stays false; a device with no scroll class at all, which is
what a virtual pointer under Xvfb or in a VM is, still arrives as buttons 4–7,
now as XI2 button events with no emulated flag. Mouse lock is
`xcb_grab_pointer` plus `xcb_xfixes_hide_cursor` plus a warp to the centre,
held only while the window has keyboard focus, and what it reports is
`XI_RawMotion` selected on the root for the length of the lock: the device's
own report, delivered whoever holds the pointer grabbed, and made by no warp —
so the recentring warp, which a position could never be told apart from the
hand, contributes nothing and the motion path stops counting deltas while raw
events are live. Both figures a raw event carries are used, exactly as
Wayland's relative pointer gives both: `axisvalues` (accelerated) is
`MouseEvent::delta` and `axisvalues_raw` (the driver's own, before any pointer
curve) is `rawDelta`, which is what aiming a camera wants. The grab's
`owner_events` is off for that reason and no other: with it on the server hands
the same raw event to the root's selection twice — once on the normal delivery
up from the window under the pointer and once in the delivery to every root a
raw event always gets — and every delta would be doubled. Without XI2 all of
this falls back to the core pointer path unchanged, wheel buttons and
warp-measured deltas included, and that path is a test of its own. The cursor
theme and its size are
xcb-cursor's to read out of the same `RESOURCE_MANAGER` (`Xcursor.theme`,
`Xcursor.size`, and a size derived from `Xft.dpi` when neither names one,
plus `XCURSOR_PATH` and `XCURSOR_SIZE` from the environment — but not
`XCURSOR_THEME`, which xcb-util-cursor does not look at), and it reads them
only at `xcb_cursor_context_new`, so a `RESOURCE_MANAGER` change frees the
context and the cursors cached from it and builds both again. The clipboard is
the `CLIPBOARD` selection (`Window/X11Clipboard-Linux.{h,cpp}`, owned by the
connection and installed into `Core`'s `Clipboard` through the same backend hook in
`Core/App/Clipboard-Linux.h` the Wayland one uses), and where Wayland needs the
serial of an input event on a focused surface of ours, here the owner is a 1x1
`InputOutput` window made on first use and never mapped — so a plugin copy
with no toplevel and no keyboard focus can still copy. A copy takes the
selection with `xcb_set_selection_owner` and checks with
`xcb_get_selection_owner` that it took; a `SelectionRequest` is answered with
`TARGETS`, `UTF8_STRING`, `text/plain;charset=utf-8`, `text/plain`, `STRING`
and `TEXT` for text and
`text/uri-list` for files (the list built by `linuxUriList`, which both
backends now share), honouring a requestor that names no property and refusing
`MULTIPLE` and everything else with a `SelectionNotify` naming none; a
`SelectionClear` drops the store. A read is `xcb_convert_selection` into one
property on that window followed by `X11Connection::dispatchUntil`, the loop
source's own drain-poll-dispatch run by hand for a bounded 2s, so a window whose
`ConfigureNotify` lands beside the answer still gets it; our own selection is
answered from the store with no round trip, since the conversion would be served
by the thread waiting for it. `TARGETS` is asked first and decides both
`hasText` and which target to convert, an owner that will not answer it holds
nothing, and an `INCR` reply is read chunk by chunk off the `PropertyNotify`s.
Sending `INCR` is not implemented: a selection larger than one request to the
server is refused rather than truncated.

Embedding is the other half of the X11 backend and the reason for it.
`Window/EmbeddedView-Linux.cpp` is an `EmbeddedView::Native` that is an
`X11WindowSurface` and nothing more — no `LinuxWindowNative`, no options, no
`WindowEvents`, because there is no `Window` above it and the host decides what
a toplevel decides for itself. The child is an `xcb_create_window` InputOutput
window of the host's id, `XCB_COPY_FROM_PARENT` in depth and visual, with no
background pixmap so the host's own paint stands until ours does, and the same
`x11WindowEventMask` a toplevel selects (now in `X11Connection-Linux.h`, so both
take it from one place); being an `X11WindowSurface` is the whole of the
integration, so a `GPUView` inside presents through the same child-window path
and the seat reaches the content through the same `X11Input`. The host's window
is watched, never owned: `StructureNotify` is selected on it — unless it is a
window of this copy's, whose own mask that would replace — and the id is kept in
a second list on the connection (`watchForeignWindow`, dispatched after the
window's own target) rather than in the id map, which would take that window's
routing away from it. The parent's `ConfigureNotify` sizes the surface until
`setBounds` is first called and never after, a `ReparentNotify` moves the watch,
and only the child's own `DestroyNotify` is acted on, since the server hands a
departed client's ids straight back out; a notice the server sent rather than
one we asked for sets `X11WindowSurface::inferiorsGone`, so the view children
the server reaped with it are unregistered without a `DestroyWindow` each. With
no window at all — no connection, `EACP_HEADLESS=1`, a host id of 0 — the
surface is surfaceless and its content is still laid out at its point size,
like a headless toplevel. `setPixelsPerPoint` is the whole of the
scale (0 means 1 — X11 has none to read) and everything follows from it: the
pixels the surface covers, rounded outwards so no seam of the host's window
shows, the points its content is laid out in, and the event positions
`X11Input` now divides by the window's scale. Keyboard focus is the toplevel's
rule unchanged — a click inside takes it with `xcb_set_input_focus` and nothing
gives it back, which is what every Linux plugin does.
`Tests/Graphics/EmbeddedViewTests-Linux.cpp` is the suite: 17 cases in a binary
with a plain `main` that plays host itself, its own xcb connection owning the
parent window and eacp driven only through `getEventLoopFd()`/`pumpEventLoop()`,
2 of them seat-driven and so Xvfb-only;
`Present/anEmbeddedViewPresentsIntoItsHost` in `Tests/GPU` is the swapchain
half. `Apps/Plugins/X11Host` and `Apps/Plugins/X11Plugin` are the in-tree DAW
stand-in: a host app whose window id crosses a four-function C ABI
(`Apps/Plugins/X11PluginABI.h` — `open`, `loop_fd`, `pump`, `close`, mirroring
CLAP's gui and posix-fd extensions) to a `dlopen`ed plugin copy that animates a
`GPUView` from a 60 Hz `Timer` and reaches the host's loop only through that
descriptor. When the host executable is itself an eacp app, none of that is
needed: the copy running the process's root loop (`EventLoop::run`, or an
outermost `runFor`) advertises a bridge — `EACP_ROOT_LOOP=1` beside
`EACP_ROOT_LOOP_BRIDGE=<pid>:<address>`, the address of a static C table of
`attach(fd, pump, context)`, `detach(fd)` and `stop()` in the root copy, the
same environment channel `EACP_ROOT_LOOP_THREAD` is on Windows and so no
`-rdynamic` on any host — and a copy for which `Platform::isDLL()` is true
hands its epoll fd across it on the first thing that defers work
(`attachCurrentThreadAsMain`, the first `callAsync`, `addLoopSource`, a
`Window`, `Detail::runAsPlugin`). The root copy pumps that fd as a loop
source, both on readiness and as a `prepare` before it waits, so a hosted
`Window`, `Timer`, `callAsync` or `Apps::run<T>` app runs with neither side
knowing the other; `stopProcessRootLoop` is the table's `stop`, which is how
a hosted app's `Apps::quit()` ends the thin host. The hosted `LoopState`
detaches in its destructor, before its epoll fd closes and before `dlclose`
unmaps the image, and the root holds each guest's pump behind an atomic it
clears on detach, so a callback already copied out for the round calls into
nothing, so a bare `DynamicLibrary::close()` inside a loop round is as safe
as `Plugins::unload`'s deferred one. The pid
is part of the advertisement because a child process inherits the environment
without the address space, and a magic/size pair refuses a copy built from
another revision. Under a foreign host nothing advertises and the path is
inert. `Tests/Core/RootLoopTests-Linux.cpp` (12 `RootLoop/` cases over the
`RootLoopTestPlugin` fixture) covers it, and `Apps/Plugins/PluginHost` with
`DemoPlugin` — both now a `GPUView` (`Apps/Plugins/SpinningTriangle.h`), so
the pair builds wherever `EACP_HAS_GPU` does — is the demo: the plugin's
toplevel, its timer and its `callAsync` all run off the host's loop. `X11Host`
now takes both paths at once, since it is an eacp app as well: the plugin
attaches through the bridge and the host registers the same fd through the C
ABI, and `addLoopSource` keeps whichever came last.

The opposite direction, a foreign X11 client inside our layout, is
`Window/NativeChildSurface-Linux.cpp`: the host side of VST3's
`kPlatformTypeX11EmbedWindowID`. Its container is an `xcb_create_window`
child of the X11 window the view is in — a toplevel on the X11 backend or an
`EmbeddedView`'s child, whatever `dynamic_cast<X11WindowSurface*>` of
`linuxWindowForView` finds, and nothing in a Wayland or headless window, where
the handle is null (logged once for Wayland, naming `EACP_WINDOW_SYSTEM=x11`)
and no X connection is opened for it. It is not a presenting view's child
(`ViewSurfaceBackend`), because those are destroyed whenever the view hides
and destroying a window destroys the client in it: instead the view registers
itself as a `LinuxNativeChild` (`Window/LinuxWindowSurface-Linux.h`), which
`View-Linux.cpp` calls `sync()` on wherever it syncs a presenting view's
surface — bounds, an ancestor's move, visibility, the window's scale — and
`release()` on wherever it releases one. A sync places the container at the
view's origin in window pixels, rounded outwards as an `EmbeddedView` is,
reparents it if the view is now in another window, and maps or unmaps it; a
release (the view leaving its window, or the window going) unmaps it and
parks it on the root, so the id is stable for the surface's life and a
client outlives the window it was in. The container selects
`StructureNotify|SubstructureNotify|SubstructureRedirect|FocusChange`, a
`do_not_propagate` mask for core
pointer events and the XI2 pointer events (which the seat drops, the container
being in no map), so a press the client ignores reaches no view of ours; keys
are left to propagate to the window above. Its events come from
`X11Connection::addEventObserver`, a per-owner list called for every core
event before routing, since a substructure event names the client rather than
the container. Clients are whatever is created in or reparented into it: each
is sized to fill the container (the embedder decides, per XEmbed), and kept
that size: a client's own `ConfigureWindow` comes to the container as a
`ConfigureRequest`, as it does to GtkSocket, and is answered with the
container's size and a synthetic `ConfigureNotify` in root coordinates, so
GTK's plug sizing itself to 200x200 once shown never shows at that size; a
`MapRequest` maps a client without `_XEMBED_INFO` and re-reads the flag of one
with it. Each is selected for `PropertyChange` unless it is a window of this
copy's, mapped or unmapped by the `XEMBED_MAPPED` bit of its `_XEMBED_INFO`,
and sent `XEMBED_EMBEDDED_NOTIFY` (version 0) the first time it has one —
which may be long after it arrived, since `gtk_plug_new(id)` sets the property
after its `CreateNotify` — followed by `XEMBED_WINDOW_ACTIVATE` when the window
is active and `XEMBED_FOCUS_IN` when a client has the focus. It is given the X
focus with `XEMBED_FOCUS_IN` on `XEMBED_REQUEST_FOCUS`. Activation follows the
focus of the window the container is in (its `FocusIn`/`FocusOut`, read from
the same observer, and `xcb_get_input_focus` when the container arrives in a
window): `XEMBED_WINDOW_ACTIVATE` while the focus is on that window or inside
it, `XEMBED_WINDOW_DEACTIVATE` when it leaves, and when parked. The container's
own focus events say whether a client has the focus: `XEMBED_FOCUS_OUT` when
the focus leaves the container — the host's window taking the keys back, or
the window losing them, which sends it before the deactivate — and
`XEMBED_FOCUS_IN` when it arrives inside by any route. Messages to a client are
sent checked with the error discarded, since a client may destroy its window
before it is told. Destroying the surface unmaps every child and reparents it
to the root before destroying the container, as XEmbed says an embedder
ends, so a plugin's later `XDestroyWindow` is not a `BadWindow` (which Xlib's
default handler turns into an exit). A host window the server reaped
(`inferiorsGone`, or the container's own `DestroyNotify`) is never asked about
again. `backingScale()` is the window's `LinuxWindowSurface::scale` (1 in
none), and `onBackingScaleChanged` is fired from `sync()`, which every scale
change already reaches; `reportBackingScale` in `NativeChildSurface.cpp` is
the cross-platform half, comparing against the last value asked for or reported,
and macOS reports from `backingScaleChanged` while Windows reports on
placement and on `WM_DPICHANGED_AFTERPARENT`.
`Tests/Graphics/NativeChildSurfaceTests-Linux.cpp` is the suite: 22 cases in a plain-`main` binary like `EmbeddedViewTests`, a second xcb
connection of the test's own playing the plugin, and
`Wayland/aNativeChildSurfaceHasNoHandle` in `WaylandWindowTests`.

Under both is the Vulkan backend (`GPU/Vulkan/`): everything from `Device` to
`RenderPass` is real, the drawable `Frame` presents a swapchain image, and
`GPUView-Linux.cpp` owns the swapchain over the view's subsurface or child
window (`eacp-vulkan` defines `VK_USE_PLATFORM_WAYLAND_KHR` and
`VK_USE_PLATFORM_XCB_KHR`, and the instance enables `VK_KHR_wayland_surface`
and `VK_KHR_xcb_surface` each when the driver offers it, so one binary presents
to either; mailbox or FIFO; frames in flight on the context timeline; rebuilt
on resize and `OUT_OF_DATE`; continuous mode paced by whatever answered
`requestFrameCallback` — the compositor on Wayland, the pacer on X11 — with
`setMaxFps` skipping early ticks rather than running a timer, a skipped
tick's request backed by a one-shot `callAfter` one interval later, since Weston
15 can leave a commit with nothing new in it unanswered; once, until a callback
comes, so an occluded surface still idles), every pipeline
built through one `VkPipelineCache` persisted under `$XDG_CACHE_HOME/eacp/`,
with the off-screen `renderNativeContent` path
unchanged beside it. The GPU module knows the window system only as the
`NativeSurfaceHandle` it branches on in `createSurface()` and neither links
nor includes it. Under `EACP_HEADLESS=1`, with neither `WAYLAND_DISPLAY` nor
`DISPLAY` to reach, or when the preferred backend cannot connect, a window is
built with no surface, exactly the headless backend this grew out of. Device loss is terminal (no `VkDevice`
rebuild; `onDeviceRestored` never fires).

The text half is `Text/GlyphRasterizer-Linux.cpp` on FreeType, HarfBuzz and
fontconfig, found by pkg-config through `CMake/FindLinuxText.cmake` into one
`eacp-linux-text` target that `eacp-text` links PRIVATE, so nothing above the
module sees a FreeType header; fontconfig is reached only through
`Text/FontDiscovery-Linux.cpp`, the discovery half the web replaces with its
bundled-font registry. Above it sits the one piece of `eacp-text` that
is portable but only the FreeType rasterizer calls: `Text/Bidi.{h,cpp}` and `Text/UnicodeBidi.h`,
the Unicode Bidirectional Algorithm (UAX #9) over tables generated from the
Unicode 16.0 database, run as a paragraph pass before itemization so a mixed
Hebrew/Arabic/Latin line shapes in visual order. It is built on all three
platforms and called on none of the others: CTLine and IDWriteTextLayout
reorder inside themselves, so `GlyphRasterizer::shape()` returns visually
ordered glyphs everywhere and nothing reorders twice. All of it makes
`eacp-text` real on Linux and with it `eacp-ui`, `eacp-svg` (`SVGComponent`,
the one SVG renderer everywhere, over `Path`'s recorded geometry), `Apps/UI`,
`Apps/SVG` and `Apps/GPU`'s `GlyphAtlas` and `VariableFont`. It needs font files as well as libraries — a font test asks
fontconfig for a family and self-skips when nothing resolves, so an
installation with no fonts runs the Text suite as a silent green;
`EACP_REQUIRE_FONTS=1` turns that skip into a failure, and the packages CI and
the `Dockerfile` install for it are `libfreetype-dev libharfbuzz-dev
libfontconfig-dev fonts-dejavu-core fonts-dejavu-extra fonts-droid-fallback
fonts-noto-color-emoji`. FreeType draws bitmap (CBDT/sbix) and COLRv0 colour
glyphs; a COLRv1-only emoji font (Fedora's Noto Color Emoji) is colour only
where HarfBuzz 13+ provides `harfbuzz-raster`, which the finder links when
found (`EACP_HAS_HB_RASTER`, PRIVATE; `-DEACP_USE_HB_RASTER=OFF` declines it)
to paint those glyphs — without it they come back as masks, empty for Noto.

The `WebView` is WebKit behind an engine layer (`Docs/Linux.md`, "WebView",
with the feature table): `WebView-Linux.cpp` is the engine-agnostic front
(options, `trustedOrigins`, scheme and streaming providers, popups, the
bridge) speaking the commands and events of `WebView/Engine/Protocol.h`, and
`Engine/WebKitEngine-Linux.cpp` is every WebKit call, one source built against
WebKitGTK 4.1 or WPE 2.0 through `WebKitCompat-Linux.h`. On the `gtk` backend
(`GtkBackend-Linux.cpp`) each `WebView` starts its own `eacp-webkit-helper`
(`Engine/WebKitHelper-Linux.cpp`, found through `EACP_WEBKIT_HELPER`, beside
`Plugins::getProductModulePath()`, or in the build tree) over a socketpair
handed down as fd 3; `RemoteEngine` frames each message as two little-endian
lengths, its JSON and a raw body, and reads on an `FdWatcher`, so it runs
under a host's `pumpEventLoop()` too. The helper runs `gtk_main`, keeps the
page in a `GtkOffscreenWindow` until the `WebView` is in an X11 window, then
makes a `GtkPlug` inside the `NativeChildSurface` container that fills it
(XEmbed), and sends back focus changes and the keys the page leaves unhandled;
the window's scale reaches it as zoom, since WebKitGTK reads its own once. It
dies with its parent (`PR_SET_PDEATHSIG`) and is reaped from the loop, and a
helper that dies answers every open request with an error and fires
`onNavigationFailed`. A copy linking it prefers X11 (`linuxPreferX11()`
from a static initialiser kept by `--undefined=eacpWebViewLinuxPrefersX11`;
`EACP_WINDOW_SYSTEM` still wins, and a page in a Wayland window stays off
screen and logs once), and `isRuntimeAvailable()` needs the helper, `DISPLAY`
and a preference that is not Wayland. The `wpe` backend runs the same engine
in process (`InProcessEngine`, `WpeBackend-Linux.cpp`) and presents through a
child `GPUView`, still without input. `eacp-webkit-protocol` builds on every
Linux build (`WebEngineProtocolTests`, no display); on `gtk` every
`WebViewTests` group and `WebViewGtk` carry the ctest label `webview-x11` and
the `eacp-linux-display` lock, because the helper needs an X server even for a
headless view.

What stays absent is `EACP_HAS_CONTEXT`: no 2D `Context`, so `Font`,
`TextMetrics`, `TextInput` and the retained layer classes are
left out of the Linux source list rather than stubbed, and with them
`Apps/Graphics` and the `Apps/GPU` examples that paint a 2D overlay. `EACP_HAS_CONTEXT` is also a PUBLIC compile definition on
`eacp-graphics`, and the `Graphics.h` umbrella leaves those headers out
where it is 0. `Path` is there as recorded geometry only
(`Primitives/Path-Linux.{h,cpp}`, Android's too), which is what
`SVGPathParser` builds into. Every GPU test but the Metal-only
`TextureInteropTests.mm` runs there on lavapipe.

`-DEACP_BUILD_GRAPHICS=OFF` is the only way to build Linux without any of this;
there is no Linux-specific switch. The `Dockerfile` reproduces all four steps
of the CI Linux lanes (`ci-build` passes `-LE webview-x11` as the plain test
step does):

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

`EACP_VK_SOFTWARE=1` prefers a CPU device (Mesa's lavapipe), mirroring
`EACP_D3D12_WARP`; `EACP_REQUIRE_GPU=1` makes `GPUTests` fail rather than
self-skip when no device came up; `EACP_VK_VALIDATION=1` turns on
`VK_LAYER_KHRONOS_validation` with a debug-utils messenger that logs. The
second and third commands are how the window and present tests run for real,
one window system each: `Scripts/with-weston` (also `with-weston` in the image)
wraps a command in a headless Weston session (the GL renderer where a
`/dev/dri/renderD*` node exists, the no-op one otherwise or if GL fails;
`EACP_WESTON_RENDERER=gl|noop` forces one), which is where
`WaylandWindowTests` and `GPUTests`' `Present` cases run, and
`Scripts/with-xvfb` (`with-xvfb`) wraps one in an Xvfb with no window manager
at all — the harshest thing a toplevel meets — exporting
`EACP_WINDOW_SYSTEM=x11` and `EACP_XVFB_OUTPUT`, which is where
`X11WindowTests` (50 cases over two sources, its own `main` defaulting the
same override so the binary run by hand on a desktop still tests X11; the 9
`X11/clipboard` ones in `X11ClipboardTests-Linux.cpp` drive a second xcb
connection as another client, on a thread of its own where it has to own the
selection while eacp blocks reading it), `EmbeddedViewTests` (17, the
same default), `NativeChildSurfaceTests` (22, the same default) and the same `Present` cases run over `VK_KHR_xcb_surface`. Only
the X11 suites are filtered in and out; everything else already ran under
Weston. `with-xvfb` sets `MESA_VK_WSI_DEBUG=sw`, since Xvfb has no DRI3 and a
hardware Vulkan driver presents to an X server only through it; lavapipe
presents through shared memory either way (`Docs/Linux.md`).
`EACP_REQUIRE_DISPLAY=1` makes those tests fail rather than self-skip
without a display server, as
`EACP_REQUIRE_FONTS=1` does for the font tests. Weston's headless backend has
no seat, so Xvfb is the first place input is exercised on any lane: 19 of the
`X11WindowTests` cases and 2 of the embedded ones drive the server's own
pointer and keyboard through XTest, and under XWayland — where the compositor
owns the seat, so neither XTest nor a warp
reaches anything — they self-skip again. Two more need no display at all: a
scroll valuator and an emulated wheel button are arithmetic, and neither server
this suite can run on has a device with a scroll class to drive one for real.
Five more rewrite the root's
`RESOURCE_MANAGER` to drive the scale and the cursor theme, and one drives
RandR, all keyed on `EACP_XVFB_OUTPUT`: a desktop's resource database and
screen size belong to the desktop, so on a real session they skip and the rest
of the suite runs at whatever scale that session named. A display has one
pointer, one
keyboard, one focus and one clipboard, and with no window manager under Xvfb
every window a case opens lands on top of the last one and exposes it into a
repaint. A ctest entry is a group of cases, not one case:
`Tests/CMakeLists.txt` sets `NANO_TEST_GROUP_BY PREFIX`, so the cases named
`X11/...` run in one process behind the entry `X11`, and
`Tests/Graphics/CMakeLists.txt`, `Tests/GPU/CMakeLists.txt` and
`Tests/WebView/CMakeLists.txt` give the groups a
`RESOURCE_LOCK` by name: `eacp-linux-display` over `X11`, `EmbeddedView`,
`NativeChildSurface`, `Present`, `WebViewPresent`, `WebViewGtk` and, on the
GTK backend, every `WebViewTests` group, and `eacp-system-clipboard` over `X11`, `Wayland` and `Tests/Core`'s
`Clipboard`. Each serialises its own set under `ctest -j` while the rest of the
suite runs beside them. One case runs on its own through its binary
(`X11WindowTests --test X11/windowComesUpAtItsConfiguredSize`), one group
through `ctest -R '^X11$'`.
`DisplayLinkTests` is a fourth Linux-only binary and a headless one: it plays
host to the loop, as `EmbeddedViewTests` does, so
`DisplayLink/ticksOnlyWhenPumped` needs a plain `main` outside `Apps::run`,
which `pumpEventLoop`'s refusal to re-enter would otherwise make a no-op.
See `Lib/eacp/GPU/README.md`.

## The Web Target

`-DCMAKE_TOOLCHAIN_FILE=<emscripten>/cmake/Modules/Platform/Emscripten.cmake`
(or `emcmake cmake`) builds wasm32 for a browser or node: `Core`, `Network`'s
client half, the four device-free pieces, `Graphics` (windows, views and
input), `GPU` over WebGPU and `Text`, `UI` and `SVG`, and of the examples what
the same capability gates as everywhere let through: `Apps/Web` (`HelloLoop`,
`HelloNetwork`, `HelloInput`), the `Apps/GPU` examples with no 2D overlay,
`Apps/UI`, `Apps/SVG`, the component apps of `Apps/Graphics` and, unchanged,
`Console`, `ZipDemo`,
`OnlineResourceDemo`, `Http` and `BasicHttp` (no socket apps, no
`Apps/Plugins`, no `EmbeddedViewDemo` or `TrayApp`; `plan.md` is the roadmap
to the rest). It is browser-first:
one thread, no `-pthread`, so the output is plain static files needing no
cross-origin isolation headers: `<app>.js` with the wasm embedded
(`-sSINGLE_FILE=1` under `EACP_WEB_SINGLE_FILE`, default `ON`, for every
browser-capable `eacp_web_executable`; `OFF` puts `<app>.wasm` beside it), so
a page runs from `file://` with no server.
`CMake/Web.cmake` (included before any target, for `-fwasm-exceptions`
everywhere) gives `eacp_web_executable(<app> [NESTED_PUMP])`, which
`eacp_add_app` calls itself there (a harness made with `add_executable` calls
it directly): the shared link
options (`-sEXIT_RUNTIME=1`, growable memory, 1 MB stack), with `NESTED_PUMP`
linking `eacp-core-nested-pump` for an example that blocks in `main()` and
running its launcher under the test node, and one `<app>-run` target
that opens the app in the default browser through `CMake/Web/Launch.mjs`,
whose `node` and `headless` (headless Chrome) modes only the ctest entries
use. Every such app also gets its own `<app>.html` beside its `.js`:
`CMake/Web/Host/app.html` with its name, description, flags,
companion and arguments filled into `@EACP_WEB_PAGE_...@` placeholders at the
end of configure, which sets `Module` with a `canvas` and the output pane and
checks for WebGPU and JSPI first (`?arg=` replaces the arguments, `relay=1`
reports to the launcher, `gallery=1` shows the link back to the list), one
page per app since a runtime lives on its global `Module` and exits for good;
`<app>-run` opens that page as a `file://` URL and returns (`Launch.mjs
open`), or, for an app with a `COMPANION` or with `EACP_WEB_SINGLE_FILE` off,
serves the app's directory, opens it from there and relays its output and exit
code (`browser`); `web-gallery` lays out every app `eacp_web_executable`
registered (with its `DESCRIPTION`; `NO_GALLERY` for a harness) in
`<build>/web/`, pruning what it no longer writes, whose `index.html` has the
app list written in at configure (`@EACP_WEB_GALLERY_MANIFEST@`, no fetch)
and links to each page, and which `web-gallery-run` opens from `file://`.
Its `webgpu` and `console` flags are read off the app's links
(`eacp_web_links_target`: links `eacp-gpu`; links no `eacp-graphics`, or says
`CONSOLE`) once configure has made them all.
Per-platform files are `Thing-Web.cpp`, and the
`EMSCRIPTEN` branch comes before `UNIX`, which Emscripten also sets.
`EventLoop-Web.cpp` makes the browser's loop eacp's: `callAsync` drains on a
later turn, `callAfter` is one JS timeout for the nearest deadline, `Timer` is
`setInterval`, both plain JS timers holding no runtime keepalive. Unless the
executable links the nested pump, `run()` does not return: it unwinds the
stack to the browser as an exception would (a `catch (...)` does not stop it),
running the destructors of `main()`'s locals before the app is constructed,
and `quit()` does `run<T>()`'s teardown (destroy the app, then the shutdown
pass of `App/Shutdown.h`, the pool's stop among its callbacks, then the
`callAfter` timers) and exits the runtime with the return value, so
`main()` holds nothing in a local the app needs. A
nested pump (`runEventLoopFor`/`Until`, `Async::waitFor`, the blocking HTTP
calls, `OnlineResource::fetch`) needs JSPI and so exists only in executables
linking the `eacp-core-nested-pump` object library, which the test suites do
and apps do only through `NESTED_PUMP`; elsewhere a positive `runFor` throws, `httpRequest` returns an
error and `fetch` throws, each naming the library. HTTP is `fetch()`
(`Http-Web.cpp`/`.js`) and WebSocket the browser's (`WebSocket-Web.cpp`/`.js`),
with the browser's limits (CORS, runtime-owned headers, opaque redirects, no
WebSocket headers, close codes 1000/3000–4999) written into the public
headers; both JS libraries abort what is in flight when the runtime exits.
Processes (`Process-Default.cpp`, shared with iOS), dynamic libraries
(`eacp_add_plugin` is a configure `FATAL_ERROR`; `eacp_add_hot_reload` is
static), clipboard, alerts and pickers are the stub paths; the file system is
in-memory and nothing persists. The suites run under node, one ctest entry per
group discovered at ctest time (`<suite>.discovery` fails when a suite cannot
be listed), against `Tests/Network/Web/TestServer.mjs` as a fixture, with
`EACP_WEB_TEST_NODE` a node that has JSPI (25+, or a node 24 named with
`--experimental-wasm-jspi` as a list). `eacp_web_add_app_tests` registers
`HelloLoop`, `HelloNetwork`, `Console`, `ZipDemo`, the
`QuitWithTimerHarness` and `QuitWithFetchHarness` real-exit checks and
`WebWindowHarness` (a real canvas driven by synthesised DOM events in a page,
a headless window under node), built
without JSPI as apps are, and the `NESTED_PUMP` examples `OnlineResourceDemo`,
`Http` and `BasicHttp` (each taking an httpbin-compatible server as its
argument, `https://httpbingo.org` by default, given `TestServer.mjs` as a
companion in ctest), as
one entry under plain node each and one `<app>Headless` entry in the headless
Chrome configure found (`EACP_WEB_CHROME`). Every web executable links
`CMake/Web/UncaughtException.js` as a `--post-js`, which turns a C++ exception
escaping `main()` or a callback into an `abort()` with its message, so a page
ends too (`ThrowFromMainHarness`). `Docs/Web.md` is the account.

`EACP_HAS_DRAW` is on there: a `Window` is a `<canvas>` — the page's
`Module.canvas` for the first, one of its own for every other
(`Window/Window-Web.cpp`, the DOM half in the JS library
`Window/Window-Web.js` that `eacp-graphics` adds to every link) — on the
Linux-neutral seam Android reuses: `View-Linux.cpp`'s records,
`LinuxWindowState`, the headless native under node or `headless`, and the
click counter, wheel frame and cursor tracker now in the portable
`Window/PointerTrackers.{h,cpp}` that the Linux seats share. Canvas pointer,
wheel, key and focus events are dispatched from inside the DOM event (a kept
key prevents the page's default); keys map from `KeyboardEvent.code`
(`Graphics/Keyboard-Web.cpp`, native unit the `KeyCode`); `Display` is the
screen, the viewport and `devicePixelRatio` (watched through `matchMedia`);
`DisplayLink` and a presenting view's frame callback are
`requestAnimationFrame` (`Helpers/AnimationFrame-Web.cpp`, a 60 Hz timeout
under node). A presenting view gets the whole canvas as
`NativeSurfaceHandle::Kind::Web`, `surface` the canvas's CSS selector as a
`const char*`, `window` the window id; `EmbeddedView` is not built.

`EACP_HAS_GPU` is on there too: `eacp-gpu` is a WebGPU backend
(`GPU/WebGPU/WebGPUContext.h` and the `-Web.cpp` file beside each backend's)
over Emscripten's `emdawnwebgpu` port, which `eacp-gpu` compiles with and puts
on every link that takes it (`--use-port=emdawnwebgpu`). Shaders are WGSL from
`eacp-gpu-codegen`'s own emitter (`ShaderBackend::WebGPU`, `emitWgsl`,
`ShaderBuilder-Web.cpp`; device-free, so `GPUCodegenTests` checks it on every
platform), and a hand-written source is `ShaderSource::wgsl`: nothing in a
page compiles MSL, HLSL or GLSL. The bindings are one group — uniforms at 0,
storage slot `n` at `1 + n`, texture slot `n` at `17 + n`, its sampler at
`33 + n` (`Codegen/ShaderBindings.h`) — and the backend builds each
pipeline's layout by reading the WGSL's one-line `@group(0) @binding(n) var`
declarations. The device is asynchronous in a browser, so `CMake/Web/WebGPU.js`
(a `--pre-js` from `eacp-gpu`) acquires it before `main()` through a run
dependency, with every adapter feature and its highest limits; with no
`navigator.gpu` (node) every `Device` is invalid. Readbacks, waits, shader
messages and pipeline validation suspend through JSPI where the executable
links the nested pump and are skipped (reads, with a message) or optimistic
where it does not; ordering needs no wait. A `GPUView` is the canvas, in
`bgra8unorm`, paced by `requestAnimationFrame`. An app that links `eacp-gpu`
gets Chrome's GPU in its headless runs (`Launch.mjs --webgpu`) and fails its
ctest entries on a `WebGPU: ` validation line; a hand-written shader is picked
for the backend by `ShaderSource::native(ShaderDialects)`, as `Triangle` does; `Compute` and
`AsyncCompute` are such entries, and `GPUTests` runs in headless Chrome, one
page per group (`eacp_web_discover_tests(GPUTests HEADLESS)`). Occlusion
queries, timestamps, GPU mip generation, layered rendering, border colours,
multisampled sampleable depth and off-grid storage offsets are not there yet
(`Lib/eacp/GPU/README.md`, "The web").

`EACP_HAS_TEXT` is on there as well: `Text/GlyphRasterizer-Linux.cpp` is the
rasterizer, over Emscripten's FreeType and HarfBuzz ports (`eacp-text` takes
`--use-port=freetype --use-port=harfbuzz`; HarfBuzz is 3.2 there, so no
synthetic bold or slant and no `harfbuzz-raster`). Where faces come from is a
discovery behind `Text/FontDiscovery-Linux.h` — resolve a family, list the
fallback faces with their coverage and colour — which is fontconfig on Linux
(`FontDiscovery-Linux.cpp`) and on the web a registry of memory fonts
(`FontDiscovery-Web.cpp`): DejaVu Sans and Sans Mono 2.37, regular and bold
(`ThirdParty/DejaVu`, with the license), embedded into `eacp-text` through
ResEmbed under `EACP_WEB_DEFAULT_FONTS` (default `ON`; 2.1 MB of wasm, 0.75 MB
brotli) and read in place, plus whatever `Text::registerMemoryFont` adds.
`monospace` and the other platforms' fixed-pitch names resolve to DejaVu Sans
Mono and every other name to DejaVu Sans, which are also the web's
`defaultMonospaceFamily()`/`defaultUIFontFamily()`; fallback walks every other
registered family. No CJK or colour emoji face is bundled: an emoji falls back
to DejaVu Sans as a mask. `TextTests` and `SVGImageTests` run in headless
Chrome like `GPUTests` (and there the fonts are required whenever they are
embedded, `EACP_TEST_BUNDLED_FONTS`, since a page has no environment for
`EACP_REQUIRE_FONTS`); `UITests` (without `ExitTests`) and `SVGTests` under
node.

## Architecture
New source files are added directly to the module's CMakeLists.txt under the
appropriate `target_sources(...)` call. Platform-specific sources go inside the
matching `APPLE`/`IOS`/`WIN32`/`LINUX` branch.

### Core Library (`Lib/eacp/Core`)

**App/** - Application lifecycle management
- `App<T>`: Template wrapper for user-defined app structs
- `run<T>(args...)`: Template function that starts the event loop; `args` are
  copied and handed to T's constructor on every construction, restarts included
- Entry point pattern: define a struct and pass to `eacp::Apps::run<MyApp>()`.
  A struct that is one view in one window is `Graphics::ViewWindow<MyView>`
  (`Graphics/Window/ViewWindow.h`), and `Graphics::runWindowedApp<MyView>(
  options, viewArgs...)` runs one as the app with no struct written at all; a
  struct that does more still pairs its view and window in one member,
  `Window window {view, options};`
- Shutdown (`App/Shutdown.h`): `addShutdownCallback(Callback, ShutdownOrder)`
  from any thread, and `createAppScoped<T>(args...)`, a `T&` to an object a
  normal callback destroys. One pass is the whole of eacp's shutdown: in
  `Apps::run` once the app is destroyed (also after `run(func)` and
  `runConsole`), in `restart()` between destroying the app and making the
  next, and first in `detachCurrentThreadAsMain`. It runs on the main thread,
  each callback once and the list then empty for the next app: every
  `ShutdownOrder::normal` callback, last-registered first, then the `last` ones
  the same way, a normal one added meanwhile — by a callback, a `last` one
  included, or by another thread — running before the next `last` one. The
  thread cleanup is two `last` entries, re-added after each pass by the next
  use, each behind an atomic flag its own callback clears before it works:
  `ThreadPool::shared()`'s stop, added by the first thread the shared pool
  starts (`stopSharedThreadPool`), and the join of launched threads, added by
  the first `launch()` (`joinLaunchedThreads`). Either may run first: a pool
  task that launches while the pool stops adds the join again, a launched body
  that submits adds the stop again, and both run in the same pass, so normal
  callbacks may use both and everything they start is stopped and joined, at a
  `restart()` too (queued pool work dropped, `joinAtShutdown = false` threads
  still passed by while running). Work that keeps resubmitting or launching
  keeps the pass going. `stopCallAfterScheduler` stays explicit in
  `detachCurrentThreadAsMain` and at the end of `Apps::run`, after the pass: it
  is not the app's (a pass at `restart()` must not drop pending `callAfter`s),
  and stopping it after the threads leaves none to start it again.
  `Tests/Core/AppShutdownTests.cpp` (`AppShutdown/`, the `Apps::run` cases
  through `ShutdownHarness`)
- Command-line tools: `runConsole(argc, argv, body)` (`App/App.h`; or
  `runConsole(body)` after `setCommandLineArgs`), the
  `Args::Parser` that binds options to the caller's variables (`App/Args.h`,
  `Tests/Core/ArgsTests.cpp`; `parse()` reads the stored command line, so a
  body needs no argc/argv), and `Console::print`/`printError`
  (`Utils/Console.h`), plain stdout/stderr lines where `LOG` timestamps
- Role: `Platform::isStandalone()`/`isDLL()`, decided from the loaded images
  by address, never from paths: a copy in the executable is the application, a
  copy in a library a guest unless the executable claims it with
  `EACP_CLAIM_COPY` (`Plugins/ClaimCopy.h`). `Docs/Build.md`, "Who owns the
  process"
- Alerts: `showAlert(AlertOptions, onDismissed)` (`App/Alert.h`): title,
  message, `AlertIcon`, buttons, default and cancel button; returns at once
  from any thread, queues the alert (per eacp copy) so they come up one at a
  time in call order, the next let in before the callback runs, and answers
  the pressed button's index on the main thread exactly once. `NSAlert`'s
  `runModal` on macOS (a quit that ends the modal is put to the root loop
  again, and alerts queued behind it are not shown while it is pending,
  through `Threads/EventLoop-macOS.h`), `TaskDialogIndirect` on Windows
  (comctl32 v6 through shell32's manifest as an activation context,
  `MessageBoxW` only when the function cannot be found; the thread's other
  top-level windows are disabled while it is up), `UIAlertController` on iOS
  (retried on later turns while nothing can present it). Nobody choosing — a
  quit, a failed or dismissed dialog, an answer dropped unanswered (the last
  copy of the answer going answers it), headless, Linux, Android and the web
  (which never show one), a standalone app with no loop running (answered at once on
  the calling thread; `isEventLoopRunning` answers for the whole process) —
  answers `Detail::unansweredButton`: the cancel button, else the default.
  The platforms' id-to-button mappings are `Detail::` functions in
  `Alert.cpp` so every lane tests them. `setAlertPresenter` replaces the
  dialog (and the headless answer) at each alert's turn, which is how
  `Tests/Core/AlertTests.cpp` and an app's own tests see and answer alerts;
  replacing it answers the alert the old one held as unanswered.
  `Apps/Graphics/AlertDemo` is the hand check of the native dialogs.

**Graphics/** - Rendering and UI
- `Context`: Abstract base for drawing operations, backed by Core Graphics on
  Apple platforms and Direct2D on Windows; absent on Linux (`EACP_HAS_CONTEXT`)
- `View`: UI component base class with `paint(Context&)` and `mouseDown(MouseEvent)` virtual methods.
  A `keyDown`/`keyUp` override keeps every key it is handed unless it calls
  `passKeyOn()` (`dispatchKeyEvent` returns which); on Android a passed-on
  `KeyCode::Back` — its own code, not `Escape` — leaves the activity, so a view
  closes a popup on Back and passes every other press on. Keys go to the view
  that last called `focus()` (the content view when none has) and up its
  parents while each passes them on: AppKit's first responder on Apple, and on
  Windows, Linux and Android one record on the root view that the window's
  `dispatchKeyEvent` reads, dropped when the focused view leaves the tree
- `Window`: the platform window (Cocoa, Win32, UIKit, Wayland or X11) with configurable flags
- `Path`: Vector path drawing (rect, ellipse, curves)
- `Font`: CoreText / DirectWrite typography, `EACP_HAS_CONTEXT` only
- `Primitives.h`: Basic types (`Point`, `Rect`, `Color`)
- `Input/GameInput`: keyboard, mouse and gamepad state for a game loop, polled
  once a frame with `snapshot()` beside the `View` callbacks. `GameInputQueue` is a
  bounded lock-free MPSC ring (no allocation after construction) that any
  thread can push into; every snapshot reconciles against the per-key held
  state so nothing sticks after an overflow or a producer race. The Apple
  backend (`GameInput-Apple.mm`, GameController's `GCKeyboard`/`GCMouse` on a
  serial high-priority queue, shared through a ref-counted hub because the
  framework has one handler slot per device) owns a feed only once it has
  delivered an event; `GameInput-Default.cpp` returns no backend on Android,
  so it uses `Window::events.input` alone, and the Linux one is gamepads
  only, keys and mouse staying the window's. Input counts only
  while the window is key. `GameInputSource::WindowEvents` forces the window
  feed. Gamepads (`GamepadState` in `frame.gamepads()`, buttons named by
  position, raw sticks -1..1 y up and triggers 0..1, up to eight by stable id)
  come from `GCController` extended gamepads on Apple (the hub sets
  `shouldMonitorBackgroundEvents`, since GameController otherwise shows a
  controller only to the frontmost process; verified on macOS with a Switch
  Pro Controller over USB, reported as `GamepadFamily::Nintendo`, digital
  ZL/ZR, + as `Start`, - as `Back`, Capture unmapped) and from XInput on
  Windows (`GameInput-Windows.cpp`: `xinput1_4.dll` loaded by name, the
  ordinal-100 `XInputGetState` so the Guide button is `Home`, one poll
  thread per process on a 4 ms high-resolution waitable timer feeding every
  `GameInput`'s queue through a ref-counted hub like the Apple one; a
  connected slot is read every tick, an empty one once a second, the
  XInput user index is the player index, every pad is `GamepadFamily::Xbox`,
  and keys and mouse stay the window's, so `backendName()` still says
  "Window events") and from evdev on Linux (`GameInput-Linux.cpp`: no new
  dependency, one reader thread per process polling every `/dev/input/event*`
  that reports `BTN_GAMEPAD`, an inotify watch on `/dev/input` for hotplug and
  an eventfd to stop it or to hand a resumed `GameInput` the whole state, fed
  through a ref-counted hub like the Windows one; packets are pushed on
  `SYN_REPORT` stamped with the kernel's own `CLOCK_MONOTONIC` time, a
  `SYN_DROPPED` re-reads the state through `EVIOCGKEY`/`EVIOCGABS`, a pad the
  user may not open is told from a keyboard by its sysfs capabilities and
  logged once, after a 2 s grace for udev's ACL on hotplug, and the player
  index is -1). The mapping is `Input/EvdevGamepad-Linux.{h,cpp}`, device-free
  so the tests build it from a capability set: the kernel's positional codes
  (gamepad.rst) except that xpad, xpadneo and Microsoft's vendor id send
  `BTN_X`/`BTN_Y` by label, so those two swap; the right stick `ABS_RX/RY`, or
  `ABS_Z/RZ` where there is no RX/RY (Xbox over Bluetooth); triggers Z/RZ, else
  `ABS_BRAKE/GAS`, else `ABS_HAT2Y/2X`, else `BTN_TL2/TR2` as 0 or 1 (Switch);
  the d-pad `ABS_HAT0X/Y` and `BTN_DPAD_*` together; axes normalised over
  `EVIOCGABS` min/max with no deadzone (`flat` is not applied, the axes being
  raw everywhere), y flipped up; the family by driver (`xpad`, `playstation`,
  `sony`, `nintendo`) then vendor id. Joystick-class pads that report
  `BTN_TRIGGER` rather than `BTN_GAMEPAD` are not taken; Android has no feed yet.
  Axes are state, buttons follow the key rules, and disconnecting or
  `releaseAll` releases the buttons and zeroes the axes. Both feeds report
  changes only, so when a `GameInput` starts accepting again - the window
  took key focus back, `GameInputBackend::resumed()` - every pad's whole
  state is pushed once more, and a stick held across the gap counts without
  moving.
  `Tests/Graphics/GameInputTests.cpp` (28 `GameInput/` cases) drives the
  queue directly and real windows; the last one reports a controller that is
  actually plugged in and passes without one unless `EACP_REQUIRE_GAMEPAD=1`.
  `Tests/Graphics/GameInputTests-Linux.cpp` (12 cases) checks the evdev
  mapping per driver family with no device, and drives a uinput pad through
  the whole backend - hotplug, buttons, axes, resume, a reader started with the
  pad present, unplug - skipping where `/dev/uinput` or the node it makes is
  not the user's (`Docs/Linux.md`, "Gamepads").
  `Apps/UI/GamepadDemo` is the controller tester: a disc the sticks move and aim, each of the fifteen buttons doing a
  visible thing and announcing its press and release in a log, and a panel of
  every button and axis named as the pad's `GamepadFamily` prints them
- `Window/EmbeddedView`: a surface of ours inside a native view a host owns:
  an `NSView*` on macOS, a `UIView*` on iOS, an `HWND` on Windows, an X11
  window id on Linux. `EmbeddedView-iOS.mm` is the macOS one in UIKit (a
  container `UIView` added to the host's, filling and following it until
  `setBounds`, y-down with nothing to convert, `setPixelsPerPoint` ignored) for
  an AUv3's `AUViewController`, so it reaches nothing outside the view it was
  handed: no `UIApplication`, no scene, no `Window-iOS.mm`, and it compiles
  under `-fapplication-extension`. Scale is the content's own:
  `View-iOS.mm`'s `didMoveToWindow` takes the landing window's
  `traitCollection.displayScale` and fires `backingScaleChanged`, the iOS
  side of AppKit's `viewDidChangeBackingProperties`. Touches reach the content
  as in a window, the content being the outermost eacp view above the touch.
  `Tests/Graphics/EmbeddedViewTests-iOS.mm` is built into the simulator's
  `GraphicsTests`, which CI builds and does not run
- `Window/NativeChildSurface`: the inverse of `EmbeddedView` — a `View` in our
  layout whose `getNativeParentHandle()` (an `NSView*`, a child `HWND`, or on
  Linux an X11 window id) a foreign toolkit parents its own editor into, for
  plugin hosts. The macOS container clips to its bounds since the macOS 14 SDK
  stopped doing so. Not in the `Graphics.h` umbrella (it sits under
  `EACP_HAS_CONTEXT` there, which Linux lacks); include it directly.
  `backingScale()`/`onBackingScaleChanged` (the GPUView pair's shape) are the
  container's pixels per point, which a plugin format measuring editors in
  pixels needs. The Linux one is described under "The Linux Backend"
- `Window/KeyForwarding`, `KeyGrab`: `EmbedderKeyForwarder` sends the keys a
  hosted editor leaves unhandled back to the host's main window; on macOS it
  briefly makes that window key and dispatches through `NSApp` so a DAW's
  shortcut hooks and menu equivalents see them

**Threads/** - Event loop and timing
- `EventLoop`: CFRunLoop wrapper with `run()`, `quit()`, `call(Callback)`
- `callAsync(Callback)`: Schedule function on main thread, in posting order
- `runFor` (behind `runEventLoopFor`/`runEventLoopUntil`) makes one
  non-blocking pass over what is already queued before it looks at its
  deadline, so a 0 ms pump still runs earlier `callAsync` work; on Windows the
  pass ends at a `WM_EACP_QUEUED_END` thread message it posts behind the queue
- `flushMessageThread(Time::MS timeout = 10 s)`: on the main thread, runs every
  `callAsync` posted before the call, in order (a marker callback and
  `runEventLoopUntil` in 1 ms slices); returns false if the limit ran out
- `callAfter(Time::MS, Callback)`: the same, delayed. One shared scheduler
  thread serves every pending callback, so N deadlines cost one thread, not N;
  `Threads::delay` is built on it (`Threads/CallAfter.cpp`). It is stopped —
  pending callbacks dropped, the thread joined — after the shutdown pass by
  `Apps::run` and by `detachCurrentThreadAsMain` (`stopCallAfterScheduler`),
  but not at `restart()`.
  The web has no such thread: one JS timeout armed for the nearest deadline
  (`EventLoop-Web.cpp`)
- `Timer`: periodic callbacks, taking either `Time::MS` or an integer Hz
- `Mutex`, `RecursiveMutex`, `ScopedLock`, `ScopedRecursiveLock`,
  `ConditionVariable` and `SteadyDeadline` (`Threads/Mutex.h`, which includes
  no standard or platform header): public headers use these, never `<mutex>`
  or `<condition_variable>`, which cost tens of milliseconds per translation
  unit on MSVC and libstdc++. Each holds the standard type
  (`std::mutex`, `std::recursive_mutex`, `std::condition_variable`) inline in a
  `FixedSizeAny` (`Utils/FixedSizeAny.h`, no heap) sized for the largest
  standard library, MSVC's, with `static_assert`s in `Mutex.cpp`, the one file
  that includes the standard headers. Nothing is constant-initialized, so a
  mutex is never a namespace-scope global
- `Thread` (`Threads/Thread.h`): a joining thread whose header keeps
  `<thread>` out of public headers; the only wrapper eacp has, so new worker
  threads in headers use it. `ThreadOptions` (`name`, default "EACP Thread",
  empty for unnamed; `priority`, default `Normal`) is applied on the new thread
  before the body, through `setCurrentThreadName`/`setCurrentThreadPriority`
  (`ThreadUtils.h`; Linux names fitted to 15 bytes keeping a trailing index by
  `fitThreadName`). Priority follows JUCE: Apple QoS (`Normal` is
  `QOS_CLASS_DEFAULT`), Windows `SetThreadPriority`, Android per-thread nice
  (10/0/-2), and on desktop Linux no levels, only an inherited realtime policy
  dropped back to `SCHED_OTHER`. `ThreadOptions::realtime`
  (`RealtimeOptions`: period, processing time and deadline in fractional ms;
  `forAudio(frames, rate)`) replaces the priority with
  `setCurrentThreadRealtime` — Apple's time-constraint policy derived as JUCE
  does (`Threads/ThreadRealtime.h`), MMCSS "Pro Audio" through `avrt.dll`
  loaded by name and reverted when the body returns, `SCHED_RR |
  SCHED_RESET_ON_FORK` at JUCE's mid level on desktop Linux (so no thread it
  starts is born realtime), nothing on Android. A refusal leaves the thread
  `High` (`TIME_CRITICAL` on Windows) and the body still runs; `isRealtime()`
  says which, settled when `start()` returns. Where `Platform::hasThreads()` is
  false (the web) `start()` prints once and runs nothing
- `launch(body, ThreadOptions)` (`Threads/Thread.h`): the one fire-and-forget
  thread. It sits in an immortal process-wide registry until its body returns
  (a throw is logged, as in `ThreadPool`), and finished ones are joined
  outside the registry lock by the next `launch()` or by
  `joinLaunchedThreads()`, which the first `launch()` after each shutdown pass
  adds as a `ShutdownOrder::last` callback (a no-op when nothing launched; it
  skips
  the calling thread and joins what the bodies launch). Work that can block
  indefinitely — a child process, a network fetch, a pipe a peer may never
  drain, a watchdog — passes `.joinAtShutdown = false` (a `ThreadOptions`
  field only `launch` reads): it is still reaped once it finishes, but
  `joinLaunchedThreads()` passes it by while it runs and exit abandons it as
  it would a detached thread. Static destruction joins nothing, so a body
  that never returns cannot hang exit or a DLL's unload.
  `launchedThreadCount()`, for tests, counts the entries not yet joined,
  running or finished, unjoined ones included. `Thread::detach()` remains for
  a member thread that is joined on one path and let go on another
  (`HttpAsync`'s worker). Where `Platform::hasThreads()` is false (the web)
  `launch()` runs the body on a later turn of the main loop through
  `callAsync` instead, so its callers need no branch of their own
- `ThreadPool` (`Threads/ThreadPool.h`): one mutex, one FIFO, `Thread`s started
  lazily up to `ThreadPoolOptions::threadCount` (0 is one per logical core),
  each from a copy of `ThreadPoolOptions::thread` (a `ThreadOptions`, default
  name "EACP Pool") named `"<name> <index>"`, priority and realtime passed
  through; a thread is started outside the pool lock, since a realtime start
  waits for the thread to settle, and `realtimeThreadCount()` counts the grants.
  `submit(Callback)` is work alone; `submit(PoolTask)` adds `onMainThread`,
  delivered through one pool-owned `callAsync` poke, and `onCancelled`, which
  `cancelPending` runs instead; a throwing `work` is logged and skips
  `onMainThread`. A task is outstanding until its main-thread callback ran or
  was dropped, and a `waitUntilIdle`/`TaskGroup::wait` on the main thread
  delivers those callbacks itself, so it needs no running loop. `TaskGroup` is
  a tag and a count on one pool: a wait on a thread of that pool runs the
  group's queued tasks so nested waits cannot starve it, and its destructor
  cancels what has not started, waits for what runs and drops its callbacks;
  `waitUntilIdle`/`stop` from the pool's own thread asserts. `stop()` drops
  the queue and undelivered callbacks, joins, and leaves the pool reusable;
  nothing a task captured is destroyed under the pool lock, so a destructor
  may call back into the pool.
  `ThreadPool::shared()` is stopped at each shutdown pass, `restart()`
  included, by a `ShutdownOrder::last` callback the first thread it starts
  after the previous pass adds (`stopSharedThreadPool`, a no-op when nothing
  created it).
  `Tests/Core/ThreadPoolTests.cpp` (32 `ThreadPool/` cases). Without threads
  (the web) every pool has zero threads: its queue runs on the main thread one
  task per loop turn, the first submit after a pass adding the same stop, and
  the waits run it inline (`Tests/Core/ThreadlessTests-Web.cpp`)
- `DisplayLink`: CADisplayLink-backed V-sync synchronized callbacks
- `FramePacer` (`Graphics/Helpers/FramePacer.h`): the frame-rate divider
  behind `DisplayLink::setMaxFps`, `ComponentHost::setAnimationMaxFps` and
  every `GPUComponent::setMaxFps` — fires on the tick closest to due, carries
  the remainder, banks at most half an interval (`Tests/Graphics/FramePacerTests.cpp`)
- `addLoopSource(fd, events, cb)` / `removeLoopSource(fd)`
  (`Threads/EventLoop-Linux.h`, Linux only): a pollable descriptor joining the
  loop's own `poll()` set, so a Wayland or xcb connection can be pumped by
  eacp's loop without `eacp-core` linking the library that owns it; the
  four-argument overload adds a `prepare` callback run before every `poll()`,
  which is where the Wayland connection flushes its requests and dispatches
  events another reader left queued. The loop is one `epoll` instance holding
  the waker and every source, so the whole copy is a single descriptor
- `FdWatcher` (`Threads/EventLoop-Linux.h`, Linux and Android): the RAII,
  public form of a loop source for descriptors that are not eacp's own — what
  a VST3 host's `IRunLoop::registerEventHandler` maps to (its `registerTimer`
  is a `Timer` taking `Time::MS`). Calls back on the loop thread while the fd
  is readable or hung up, level-triggered. Watchers have ids of their own in
  the loop's source list beside `addLoopSource`'s one id-0 entry per
  descriptor, so several watchers on one fd (two instances of a plugin sharing
  a display connection) are each called, and destroying one never removes
  another or an `addLoopSource` entry; the epoll registration is the union of
  what a descriptor's entries want and leaves with the last. Each due entry is
  looked up again just before its call, so one destroyed earlier in the pump is
  not called. `Tests/Core/FdWatcherTests-Linux.cpp` (9 `FdWatcher/` cases)
- `getEventLoopFd()` / `pumpEventLoop()` (`Threads/EventLoop-Linux.h`, Linux
  only): the hosted loop. A plugin host that owns the process's loop watches
  the one fd (VST3 `IRunLoop`, CLAP posix-fd) or calls the pump from a timer
  or idle callback (CLAP timer-support, LV2 `idle`); one pump runs every
  ready source, every pending `callAsync`/`callAfter`/`Timer`/`DisplayLink`/
  `Async` delivery and then every `prepare`, never blocks, and is a no-op when
  re-entered. `run()`/`runFor()` are the same pump behind a `poll()` on the
  fd, so the standalone loop exercises the hosted one on every tick.
  `attachCurrentThreadAsMain` is real on Linux (not the `EventLoop-Default`
  no-op): it makes `isEventLoopRunning` true so deferred work is kept for a
  pump rather than dropped. Under an eacp host no host code is needed at
  all: the root copy advertises a bridge in the environment and a
  `Platform::isDLL()` copy attaches its fd to it on first use, so a hosted
  copy's callbacks, timers and windows run off the host's loop and
  `stopProcessRootLoop` is real (see "The Linux Backend"). No plugin SDK
  enters eacp; the VST3/CLAP/LV2 wrapper lives in the plugin project

**Network/** - HTTP and WebSocket abstraction
- `Request`/`Response` structs with `httpRequest()` function (NSURLSession on
  Apple, WinHTTP on Windows, libcurl on Linux, `HttpURLConnection` on Android,
  `fetch()` on the web, where blocking needs `eacp-core-nested-pump` and apps
  use `asyncRequest`; `Docs/Web.md`, "Networking", has the browser's limits)
- `Request::followRedirects` (default on; off returns the 3xx itself and sends
  nothing to its Location) and `Request::maxResponseSize` (0 = no limit; the
  transfer is aborted as the body arrives and reported as an error with status
  0), for both `httpRequest` and `downloadFile`. Backends share
  `ResponseSizeLimit` and `responseTooLargeError` from `HttpProtocol.h`
- `Request::maxRedirects` (negative = the backend's own limit, 0 fails on the
  first redirect; exceeding it is an error with status 0). Android has no
  setting for it, so a request that names one has its redirects followed by
  hand (`redirectedRequest` in `HttpProtocol.h`: 303 and POST-after-301/302
  become a GET, Authorization, Cookie and Proxy-Authorization dropped across
  origins, an https-to-http downgrade returned as the 3xx). WinHTTP counts the
  redirects it follows through a status callback, so only a redirect left
  unfollowed at the limit is the error
- `Request::connectTimeout` and `idleTimeout` beside the whole-request
  `timeout`; unset falls back to `timeout`, then to the backend
  (`connectLimit`/`idleLimit`). curl: `CURLOPT_CONNECTTIMEOUT_MS`, idle checked
  in its progress callback (about once a second while nothing moves).
  WinHTTP: `WinHttpSetTimeouts` plus the watchdog, which also closes the handle
  at the end of an idle gap; under an idle limit a large body is written in
  64 KiB slices with `WinHttpWriteData`, each one activity. NSURLSession: idle
  is `timeoutIntervalForRequest`; connect has no event, so a task with no
  response and no body byte sent by then is cancelled, and reported as a
  timeout only if it then ended cancelled. Android:
  `setConnectTimeout`/`setReadTimeout`
- `DownloadProgress::cancel` ends `httpRequest` as well as a download, and a
  stalled one within about 25 ms: NSURLSession's waiting thread waits in
  slices and cancels the task (a task that completed first keeps its result),
  curl drives a cancellable transfer through a multi handle polled every
  25 ms, and WinHTTP's watchdog - started for any request with a progress
  block - closes the handle. Android checks the flag only per body chunk (for
  both), so a stall there lasts until the idle or whole-request timeout. The
  web checks it, and the time limits, from a 50 ms `Timer`
- `Request::cachePolicy` (default `IgnoreLocalCache`; on Apple the request uses
  `NSURLRequestReloadIgnoringLocalCacheData`, and a request that would have
  used `sharedSession` uses one process-wide session of eacp's own with no
  `URLCache` instead, so nothing is stored either; Android
  `setUseCaches(false)`; the web `cache: "no-store"`; WinHTTP and curl never
  cache)
- User-Agent: each backend adds `userAgentToAdd(req)` (`HttpProtocol`), which
  is empty when the request has a User-Agent header and otherwise
  `defaultUserAgent()`: the mutex-guarded value from `setDefaultUserAgent`
  (empty resets), else empty on Apple/Android/web - so NSURLSession,
  HttpURLConnection and `fetch()` send the system's own - and `eacpUserAgent()`
  (`eacp/<project version>`, from `EACP_VERSION_STRING`) on Windows and
  Linux. WinHTTP's process-wide session is opened with `eacpUserAgent()`, but
  the agent is also added per request as a header, so a later
  `setDefaultUserAgent` still applies
- `Request::resumeDownload`: `downloadFile` in `Http.cpp` measures the file,
  adds `Range: bytes=N-`, and calls the backend's `downloadFileFrom(req, path,
  N)`, which picks `DownloadWrite::Replace`/`Append`/`Keep` from the final
  status through `downloadWriteFor`; an appended file that is whole reports
  200 and one a short 206 left incomplete is an error, a 416 for a whole file
  reports 200, any other 416 or a 206 elsewhere starts over without the Range.
  Ranged requests (resume, parallel chunks and their HEAD probe) send
  `Accept-Encoding: identity` unless the caller set one
  (`preferIdentityEncoding`), and WinHTTP skips its decompression for any
  request that names an Accept-Encoding, which it would otherwise replace
- `HTTP::URL` (base, ordered `QueryParameter`s, fragment; `parse`,
  `addParameter`, `toString`) and `parseQueryParameters`, which keeps order
  and repeats
- Multipart parts come from a path (`addFileField`) or from bytes already in
  memory (`addFileBytes`/`FileField::fromBytes`, no temporary file needed)
- `urlEncode`/`urlDecode` and `parseQueryString` (`HTTP/Http.h`)
- `OnlineResource` (`Network/OnlineResource/`): a file an app needs from the
  network, kept under `FilePath::appSupportDirectory() / "Resources"` and
  fetched at most once. A sidecar (`<path>.resource.json`) records the URL,
  the app-declared version and the server's ETag / Last-Modified; a later
  fetch re-downloads on a URL or version change, revalidates with one
  conditional GET when the server gave validators, and otherwise trusts the
  copy. A `.zip` is unpacked and `path()` is the folder. Three tiers: the
  stateful object (`start()` returning `Threads::Async<Result>`, `cancel()`,
  `progress()` readable from any thread), `fetchAsync(Options)` with the
  callbacks in `Options`, and the blocking `fetch(Options)` for a console app
  that needs the file before its loop runs. Destroying the object abandons
  its Async, so a dead view is never called back. The fetch is split around
  its download behind one seam (`OnlineResourceInternal.h`,
  `runOnlineResourceFetch`): `OnlineResource-Threaded.cpp` runs it on a worker
  thread, `OnlineResource-Web.cpp` on the browser's asynchronous fetch with
  the unpacking on the main thread, where the blocking `fetch` throws unless
  the executable links `eacp-core-nested-pump`. `Apps/Console/OnlineResource`
  and `Apps/Video/DownloadAndPlay` are the two users.
- `OnlineResources` (`Network/OnlineResource/OnlineResources.h`): the
  process-wide registry every `OnlineResource` reports into as it starts,
  finishes and removes, keyed by the path the file lands at. It owns the
  app's one resource directory (`setDirectory`/`getDirectory`, which is
  what `OnlineResource::defaultDirectory()` answers). An `Entry` is
  whether a complete copy is on disk and how big, what last happened
  (`Status`: idle, fetching, fetched, failed, cancelled) with the error, and
  the live `Progress` of a transfer in flight. `declare()` lists a resource
  in the directory before anything fetches it, `fetch(path)` runs one the
  registry owns, `cancel`/`remove`/`forget` act on one entry, and `clear()`
  deletes the directory — refused while anything under it is fetching.
  Listeners are called on the main thread once per loop turn after a state
  change; progress is polled. `UI::OnlineResourceMonitor` (`UI/Network/`,
  its own `eacp-ui-network` target so `eacp-ui` stays free of
  `eacp-network`) is the registry as a list with a progress bar per
  transfer and Fetch / Cancel / Delete copy / Clear all buttons.
  `OnlineResourceMonitorHost` is it as a whole component tree and
  `OnlineResourceMonitorWindow` is that host in a window of its own, so an
  app sets the directory, declares its resources and constructs one;
  `Apps/UI/ResourceMonitor` does exactly that over DownloadAndPlay's own
  folder.
- `WebSocket::Connection` (`Network/WebSocket/`): a client over the same
  platform stacks - Network.framework's `nw_ws` (`WebSocket.mm`;
  NSURLSessionWebSocketTask's cancelWithCloseCode: drops its close frame on
  GitHub's macOS runners), WinHTTP's WebSocket API,
  libcurl's `curl_ws_*` (`isSupported()` is false where libcurl lacks it, as on
  Ubuntu 24.04's 8.5.0), and on Android `java.net.Socket` through JNI with
  `Protocol.h` framing it, a reader and a writer thread per connection, the
  certificate checked against the host for `wss://` and `ws://` refused where
  the network security config refuses cleartext, and on the web the browser's
  own `WebSocket` (no caller headers: a connection given any fails; close codes
  outside 1000 and 3000-4999 sent as 1000). `WebSocket.cpp` is the one
  state machine, marshalling
  every `Sink` report to the message thread through `Threads::callAsync` and
  bounding the closing handshake with a `callAfter` holding the endpoint
  weakly (no thread of its own); each
  `WebSocket-<Platform>` file implements `Backend.h`'s `makeBackend` and
  nothing else. `Protocol.h` is RFC 6455 framing and the client handshake
  (`parseUrl`, `randomClientKey`, `clientHandshakeRequest`,
  `validateHandshakeResponse`, built everywhere), spoken by
  `WebSocket::Server` (`Server.h`: over `TCP::Listener`, an accept thread and
  one per client, clients addressed by `ClientId`, callbacks on the message
  thread like the client's), by the Android client and by the tests'
  misbehaving server.
  `Apps/Network/WebSocketDemo` runs both ends in one process. The library is
  one translation unit under a unity build, so every file-scope name in
  `WebSocket/` is prefixed `webSocket`/`WebSocket`.

**Process/** - Child process launch and control (`eacp::Processes`)
- `Process`: launch an executable with args/env/working dir; captures stdout and
  stderr, feeds stdin, and exposes `wait()`/`isRunning()`/`terminate()`/`kill()`
- `run()`: blocking convenience returning a `ProcessResult`; `runAsync()` returns
  a `Threads::Async<ProcessResult>` resolved on the main thread. `run()` closes
  the child's stdin before waiting, so a child that reads it gets end-of-file
- `ProcessOptions::commandLine` replaces `executable`/`arguments` when set. On
  Windows it goes to `CreateProcessW` verbatim (null application name), as JUCE's
  `ChildProcess::start(String)` does, so `cmd /c "vcvars.bat && cmake …"` reaches
  cmd unescaped. POSIX has no such call and runs no shell: the line is split by
  `tokeniseCommandLine` (JUCE's `StringArray::fromTokens(line, true)`: whitespace
  breaks outside double quotes, quotes stay in the tokens, empty tokens dropped,
  only the first token unquoted) and that token is spawned through `PATH`; a
  blank line does not launch. Shell syntax (`&&`, pipes) therefore only works on
  Windows, through an explicit `cmd /c`
- `mergeErrorOutput` points the child's stderr at the stdout pipe (POSIX
  `adddup2` onto `STDERR_FILENO`, Windows `hStdError = hStdOutput`): `output()`
  is both streams interleaved, `errorOutput()` stays empty. `onOutput` sees each
  stdout chunk on the reader thread as it is read, before it is appended; it is
  not called for a separate stderr. Both need `captureOutput`
- `requestStop()` asks the child to stop and returns whether the request went:
  SIGTERM on POSIX (to the whole group under `newProcessGroup`, which makes the
  child a group leader through `POSIX_SPAWN_SETPGROUP`), and on Windows
  `GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid)`, which the child sees as
  `SIGBREAK` or a console control handler. Windows needs `newProcessGroup`
  (`CREATE_NEW_PROCESS_GROUP`, which also disables Ctrl+C in the child) and a
  console shared with the launcher, so it refuses a child without its own group,
  a `noWindow` or detached one, and fails in a launcher with no console (a GUI
  app); a child with no handler ends with `STATUS_CONTROL_C_EXIT`.
  `terminate()`/`kill()` still reach the child alone. The blocking wait in
  `wait()` holds no lock (`WaitForSingleObject` on the handle, POSIX
  `waitid(WNOWAIT)` then a `WNOHANG` reap), so `isRunning()`/`requestStop()`
  answer while another thread waits (`wait()` itself stays on one thread:
  two concurrent waits on a capturing child race joining the readers); a child
  already reaped is never waited on again, and POSIX signals under the reap
  lock, so a reaped pid is never hit. `ProcessStopTests.cpp` and its `-Windows`/`-Posix`
  halves cover it through the `awaitStopRequest` and
  `awaitStopRequestWithGrandchild` child modes (`StopRequest-<platform>.cpp`).
  The Windows signalling cases need the runner to have a console of its own:
  run from a GUI app or detached, they fail and pop console windows
- Tests: the `ProcessTests` binary (`Tests/Core/Process/`), whose own `main`
  runs it as a child in a mode (`--process-child echoInput`, ...) so the cases
  need no shell; `ProcessTests.cpp` (POSIX), `ProcessTests-Windows.cpp` (the
  same options through cmd.exe), `ProcessTokeniseTests.cpp` (everywhere)
- POSIX impl (`Process-Posix.cpp`, fork/exec) shared by macOS+Linux; Windows uses
  `CreateProcessW` (`Process-Windows.cpp`); iOS and the web launch nothing
  (`Process-Default.cpp`: `launched()` false). Without threads `runAsync` and
  `BuildRunner` run their job on a later loop turn through `callAsync`
- `BuildRunner` (`Process/BuildRunner.h`): one command rerun on demand on a
  background thread, stderr merged; `onOutput`/`onFinished` on the main thread;
  `run()` mid-run coalesces into exactly one rerun; a cancelled run finishes
  with `exited == false`; cancelling or destroying it ends what the command
  started too (`ProcessOptions::killDescendants`: a job object on Windows, a
  process group on POSIX)
- Hot reload (`Plugins/`): `Reloadable` with `EACP_RELOADABLE` is the
  interface (`Apps/UI/HotReload` reloads a layout function, `Apps/GPU/HotReload`
  a `GPUView` factory held in a `Graphics::OptionalView`, replaced inside
  `onReloaded`); `HotReloadLoop`, `ReloadableLibrary` (with its
  `requiredSymbol` and `validate` refusals) and `BuildFailure` are the layers
  under it. `Docs/HotReload.md` documents all of them

**ObjC/** - Memory management bridge
- `Ptr<T>`: RAII smart pointer for Objective-C objects (handles retain/release)
- `CFRef<T>`: RAII wrapper for Core Foundation types
- `AutoReleasePool`: RAII wrapper for NSAutoreleasePool

**Utils/** - Generic patterns
- `FilePath::appSupportDirectory()` / `appCacheDirectory()`: this app's own
  folder under the per-user data and cache roots, `<root>/<Company>/<App>`.
  The names come from the embedded `AppInfo.json` (`Platform::getAppName`,
  `getCompanyName`; the company is the target's `EACP_COMPANY_NAME` property
  or the variable of that name, and its level is omitted when empty); an app
  with no `AppInfo` is named after its executable (`Files::executablePath`).
  The two-argument overloads take the names instead
- `Files::forEachEntry` / `listDirectory` / `listFiles` (`Utils/Files.h`):
  the one directory walk. `forEachEntry` calls a `VisitingFunc` per
  `DirectoryEntry` (path, `EntryKind` of the entry itself so a symlink is a
  symlink, depth, hidden) and collects nothing; the visitor answers
  `Visit::next`, `skipChildren` or `stop`. `DirectoryOptions` is recursion,
  hidden entries (a leading '.', plus the hidden attribute on Windows and
  Finder's `UF_HIDDEN` flag on Apple through the `Detail::hasHiddenAttribute`
  seam in `FilesPlatform.h`; Linux has no such flag) and a `Symlinks`
  policy — `skip` never descends a link, `follow` keeps the canonical path of
  every directory entered and silently skips one seen before, so a cycle is a
  dead end — plus a `TraversalErrorFunc` that defaults to skipping an
  unreadable entry and can answer `stop`. Each directory is read whole and
  sorted by name before any visitor call, so the order is deterministic and a
  visitor may delete what it is shown. `Zip::Writer::addDirectory`, the
  `OnlineResources` directory size and the Core ML cache's listing and sweep
  all go through it rather than a `directory_iterator` of their own.
  `DirectoryOptions::pattern` is a `matchesWildcard` list (`;` or `,`
  separated, trimmed, `*` and `?` over UTF-8 characters, ASCII case ignored)
  that filters files only, so directories are still visited and descended
- File operations (`Utils/Files.h`), all `bool` over `std::error_code`, none
  throwing: `exists`/`isFile`/`isDirectory`; `copyFile` (one regular file,
  overwrites, makes parents); `copyDirectory` (removes an existing target
  first, copies symlinks as symlinks, refuses a target inside the source or
  above it, either of which the removal would destroy); `moveFile` (refuses a
  target above the source, or inside a directory source; renames; removes the
  target and renames again only for the errors that mean something is in the
  way; copies and removes only on `cross_device_link`; any other error
  touches nothing); `removeFile` (never a directory); `appendFile` and
  `writeFileAt` (positional, never truncates). Naming mirrors JUCE so ported
  code lands on the same names: `legalFileName` is `createLegalFileName`
  (the same stripped characters, 128 characters counted as code points, an
  extension of up to 11 kept), `nonexistentSibling`/`nonexistentChild` are
  `getNonexistentSibling(true)`/`getNonexistentChildFile(…, true)`, and
  `FilePath::stem`/`hasExtension`/`withExtension` follow
  `getFileNameWithoutExtension`/`hasFileExtension`/`withFileExtension`, except
  that a dotfile has no extension, as `FilePath::extension()` already says
- `FilePath::commonAppDataDirectory`/`applicationsDirectory` are JUCE's
  `commonApplicationDataDirectory`/`globalApplicationsDirectory` (`/Library`
  and `/Applications`, ProgramData and Program Files, `/opt` and `/usr`, empty
  on Android); `appGroupContainerDirectory(id)` is
  `containerURLForSecurityApplicationGroupIdentifier` on Apple and empty
  elsewhere. `Files::applicationPath()` is `currentApplicationFile`: from
  `Plugins::getProductModulePath()`, so a plugin answers for itself, and on
  macOS `Files::enclosingBundle` of it (the bundle when the binary sits in
  `<bundle>/Contents/MacOS/`, a pure string check) when that is not empty.
  `FileWriter` is neither copyable nor movable
- `Files::openWithSystem` / `revealInFileManager` (`Utils/Files.h`) are
  JUCE's `File::startAsProcess()` and `revealToUser()`. `Files.cpp` refuses
  an empty or missing path, makes it absolute and lexically normal
  (`Detail::systemTarget`, `FilesPlatform.h`), catches everything, and calls
  the platform half in `Utils/FilesOpen-<platform>`: macOS `NSWorkspace`
  `openURL:` and `selectFile:inFileViewerRootedAtPath:`; Windows
  `ShellExecuteW` with the default verb and `SHOpenFolderAndSelectItems`
  (falling back to `explorer.exe /select,`), each under a `CoInitializeEx`
  undone only if it was the one that set COM up; Linux spawns `xdg-open`
  (never through a shell) and reaps it on a detached thread rather than as a
  detached `Process`, which would leave a zombie per call, and reveals by
  opening `Files::revealFallbackDirectory` (the parent, a pure string
  function) since selection has no portable form; iOS, Android and the web
  (`FilesOpen-Default.cpp`) answer `false`. `true` means launched, which on
  Linux is only that `xdg-open` started. Tests cover the refusals and the
  computed targets only; nothing in CI opens a file manager
- `TemporaryFile` (`Utils/TemporaryFile.h`): reserves
  `eacp-temp-<64-bit hex><suffix>` in the temp directory (or a given one),
  creates nothing, and `removeAll`s the path on destruction; move-only.
  `FileWriter` (`Utils/FileWriter.h`): `std::fstream` opened in+out — never
  `ios::app`, so `seek` can patch earlier bytes — with `truncate()` through
  `std::filesystem::resize_file`
- `Files::FileWatcher` (`Utils/FileWatcher.h`): polls paths on the main thread
  (`pollInterval`, recursive, a `matchesWildcard` `pattern`) and reports the
  changed files once per burst after `settle`; `excludedDirectories` are
  neither listed nor descended, a missing path is watched for appearing, and
  the callback must not destroy the watcher
- `Files::SourceWatcher` (`Utils/SourceWatcher.h`): a `FileWatcher` over one
  source tree, always recursive, matching `Files::sourceFilePattern` (the C,
  C++ and Objective-C source and header extensions) unless its `Options`
  name another, with the rest of `FileWatcherOptions` in `Options::watcher`;
  built from a directory alone or from `Options`
- `Pimpl<T>`: Pointer-to-implementation pattern
- `Singleton<T>::get()`: Thread-safe singleton
- `Vectors`: Container algorithms (`contains`, `eraseMatch`, `find`)
- `Base64::encode`/`decode`: RFC 4648, the framework's only implementation -
  the WebSocket handshake's accept key goes through it too
- `Zip::Reader`/`Zip::Writer` (`Utils/Zip.h`): zip archives over the vendored
  miniz, read from a file (memory-mapped) or from bytes, written to either.
  `extractAll` refuses entries that would land outside the target directory.
  `extract` (one entry to a file) and `extractAll` stream through
  `mz_zip_reader_extract_iter_*` into a `FileWriter`, one
  `Zip::extractChunkSize` (1 MiB) buffer per call, never the whole entry, and
  take an optional `ExtractProgressFunc` called before, per chunk and per
  entry, whose `false` cancels and removes the file being written.
  `Zip::compress`/`decompress` deflate a single blob as a zlib stream. It is
  compiled with `MINIZ_NO_STDIO`: every file goes through `MemoryMappedFile`,
  `FileWriter` and `Files::writeFile`, so UTF-8 paths take the same route as
  everything else. `Apps/Console/Zip` is the worked example.

### GPU rendering in a component tree (`Lib/eacp/UI/Component/GPUComponent`)

`UI::GPUComponent` is a `GPUView`'s `render(Frame&)`/`update(FrameTime)` as a
component: the `ComponentHost`'s own frame is pointed at a texture of the
component's exact pixels by `GPU::Frame::Redirect` (`GPU/Frame/Frame.h`;
`beginPass()`, `pixelSize()`, `logicalSize()`, `backingScale()`,
`drawableFormat()`, `copyDrawable()` and `isValid()` answer for the target,
everything else is the host frame's, in order on its one command buffer), and
the result is composited as a layer — clipped, ordered, faded, transformed,
captured. The host's layer walk renders components children first and siblings
in tree order, culls the ones its clips leave nothing of, and keeps a
continuous one's `update()` running while culled or hidden without asking for
a frame (`isOnScreen()`/`getVisibleBounds()` for the early return; the
rendered, culled and hidden counts are disjoint and on the host).
`targetChanged(Frame&)` is where pipelines are built, and runs again after a
device restore (`onDeviceRestored` follows the host's own rebuild through
`GPUView::deviceRestored()`); samples default to 1, not 4; the texture caps at
8192 a side; `setGpuTiming` labels every pass under the component's redirect
`GPUComponent#n` (the redirect's timing label). **GPU rendering inside a
component tree goes through `GPUComponent`, never a native child `GPUView`**,
which sits above the whole tree unclipped on every platform and cannot present
at all on Android, one presenting surface per window. `Lib/eacp/UI/README.md`
is the account (frame build order, off-screen rules, costs, a `GPUView` parity
table), "Redirecting a frame" in `Lib/eacp/GPU/README.md` the redirect;
`Tests/UI/GPUComponentTests.cpp`, `Tests/GPU/FrameRedirectTests.cpp` and
`Tests/Graphics/FramePacerTests.cpp` are the suites, and
`Apps/UI/GPUComponents` (`GPUComponents out.png [tab]` renders headless) the
stress test.

### CPU compute (`Lib/eacp/GPU/CpuCompute`)

`eacp-cpu-compute` (namespace `eacp::GPU::CpuCompute`, force-optimised in
every configuration) interprets the `ShaderGraph` a compute kernel records, on
the calling thread over plain arrays, linking `eacp-gpu-codegen` alone. It rests
on `ComputeKernel` (`Codegen/ComputeKernel.h`), the device-free half that
`ComputeProgram` derives from, so every existing kernel runs unchanged and a
CPU-only one derives from `ComputeKernel`. `Bindings` is a fixed table of
`ComputePass::portableBufferSlots` spans (the eight every backend has; `maxBufferSlots` is the Metal and Vulkan ceiling of sixteen) set through the kernel's own members;
`Executor` is a `Plan` plus a `Workspace`, allocated and validated at
construction (`isValid()`/`reason()`), with `ComputePass`'s dispatch forms and
`prepareDispatch`/`dispatchGroups` for the caller's threads. No dispatch
allocates, locks, logs or makes a syscall. Semantics, the undefined-case table
and the realtime contract: `Lib/eacp/GPU/README.md`, "Running a kernel on the
CPU"; the GPU-against-CPU test helper is `Tests/GPU/CpuCrossCheck.h`.

### DXC at run time (`Lib/eacp/GPU/Shader/Dxc.h`)

On D3D12, `GPU::Dxc::setOptions({.enabled = true, .locateLibrary = ...})` makes
every run-time `ShaderLibrary` compile through `dxcompiler.dll` (SM 6.0 DXIL,
`-O1` by default through `Options::arguments`) instead of FXC; the DLL is
loaded by path through `Plugins::DynamicLibrary`, lazily on the first compile
or by `Dxc::load()`, and nothing links it. An unloadable compiler or a device
with no Shader Model 6.0 logs once and falls back to FXC (`Dxc::status()` says
why); a shader DXC rejects leaves the library invalid, with no FXC retry.
Precompiled blobs and the backend's internal shaders are untouched, and off
Windows the options change nothing (`Dxc-Default.cpp`). The default locator is
the separate `eacp-gpu-dxc` target (`GPU/Dxc/DxcResource.h`,
`Dxc::enableFromOnlineResource()`), which fetches the official release through
`OnlineResource` into `<cache root>/eacp/DXC` so `eacp-gpu` never links
`eacp-network`; `Apps/GPU/Teapot` uses it. `Tests/GPU/DxcTests-Windows.cpp`
needs `EACP_TEST_DXC=1` for its download cases, and `EACP_D3D12_DXC=1` runs all
of `GPUTests` under DXC. "Compiling with DXC at run time" in
`Lib/eacp/GPU/README.md` is the account, including the three WARP failures
(DXIL `Htan`/`Hsin`/`Hcos`) and why `-O1`.

### ML (`Lib/eacp/ML`)

Two targets. `eacp-ml-graph` (every platform but iOS; links `eacp-core` and
`eacp-gpu-codegen`) is `ML::Graph` — inputs with fixed or enumerated shapes,
fp16 constants that land in the weight blob, the transformer ops (`linear`,
`matmul`, `softmax`, `layerNorm`, `conv`, `gather`, `concat`, `slice`,
`scaledDotProductAttention` causal or with a run-time mask lowered to bool,
`argmax`, `gelu`, `cast`) and `apply`, whose elementwise body is written over
`GPU::Float` and lowered to MIL by `Graph/Elementwise.cpp` — plus the writers
under `MIL/` (`MILWriter`, a hand-rolled `Protobuf::Writer`, `Blob::Writer`,
`Half.h`) that `build()` turns into a `Package`, which `Package::write` lays
out as an `.mlpackage`. Errors are recorded, not thrown: a failing op returns
an invalid `Tensor`, `isValid()`/`errors()` report it, and `build()` is then
empty. `MLGraphTests` (88 `MLGraph/` cases) runs on macOS, Windows and Linux.
`eacp-ml` (`EACP_HAS_COREML`: `EACP_HAS_GPU` and Apple, a PUBLIC define) is
`ML::Model` under `Model/`: `load` from a `Package`, an `.mlpackage` or an
`.mlmodelc`, `ComputeUnits` selection, `predict` blocking or `predictAsync`
on the model's serial queue resolving on the main thread, `computePlan()`,
and `MultiArray` (fp16 is IOSurface-backed and zeroed; `copyTo`/`copyFrom` a
`GPU::Buffer` converting fp16/fp32; `copyRows` into a fixed cache). Compiled
models are cached at `<cacheDirectory>/<hash>.mlmodelc`, the hash over program
bytes, `Options::weightsName`/`weightsVersion` (or the blob) and the OS build;
a hit is never recompiled because Core ML ties its Neural Engine cache to the
compiled path. The default directory is `CoreML` at the company level of the
cache root (`<Caches>/<Company>/CoreML`, the app's own folder when AppInfo
names no company), so a vendor's binaries share compiles; each use touches a
`<hash>.used` stamp, and a compile evicts least-recently-used models past
`Options::cacheBudgetBytes` (2 GiB, 0 unlimited), never one a live `Model` of
the process holds or one used within the hour, through the same
rename-to-`.trash` the temporaries take. Before macOS 27 a model with
enumerated input shapes placed on the CPU traps in BNNS on its first
prediction, so `load` refuses one where the CPU is certain (`isCpuOnly`:
`cpu`, or `cpuAndNeuralEngine` with no engine) unless
`enumeratedShapesRunOnTheCpu()`. `MLTests` (53 cases, `TestMain.cpp`
of its own) checks small programs on every compute-unit setting against fp32
references; `EACP_REQUIRE_ANE=1` asserts Neural Engine placement (CI's runners
have none). Both suites and `eacp-ml-graph` are force-optimised, and every ML
case runs in about half a second or less.
`Apps/ML/Projection` is the worked example, and the design record, decisions
and measurements are under "Design record" in `Lib/eacp/ML/README.md`.

### Key Design Patterns

- **Pimpl**: Platform-specific implementations hidden behind abstract interfaces
- **Template Factory**: `run<T>()` creates applications from user-defined structs
- **RAII**: Automatic resource cleanup via C++ destructors, especially for ObjC/CF objects
- **View Hierarchy**: Composable UI through `addSubview()`/`removeSubview()`

### Framework Dependencies

macOS: Foundation, Cocoa, CoreVideo, CoreGraphics, CoreText, Metal,
GameController, and for `eacp-ml` Core ML and Accelerate.
Windows: Direct2D, DirectWrite, D3D11/D3D12, DXGI, DirectComposition, WinHTTP.
Linux: pthreads, libcurl, wayland-client, wayland-cursor, xkbcommon, libdecor,
xcb with xcb-xkb, xkbcommon-x11, xcb-randr, xcb-xfixes, xcb-cursor,
xcb-icccm and xcb-xinput, FreeType, HarfBuzz and fontconfig, plus the Vulkan
loader, opened with `dlopen` rather than linked, and for the `WebView` where
it is installed WebKitGTK 4.1 (linked by `eacp-webkit-helper` alone) or WPE
WebKit 2.0.
Android: android, log, jnigraphics, the Vulkan loader the same way, and
`java.net`/`javax.net.ssl` through JNI for the network; no libcurl.
Web: nothing linked; the runtime's `fetch()` and `WebSocket` through
`Http-Web.js` and `WebSocket-Web.js`, JS libraries `eacp-network` adds to the
link.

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