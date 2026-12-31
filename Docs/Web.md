# The web target

The web target is eacp compiled to wasm32 with Emscripten, running in a
browser page or under node. So far it is `Core` and `Network`, the
device-free pieces that build everywhere — `eacp-gpu-codegen`,
`eacp-cpu-compute`, `eacp-ml-graph` and `eacp-webview-bridge` — and
`Graphics`: `EACP_HAS_DRAW` is on, a window being a `<canvas>` (see "Windows,
views and input"), and so are `EACP_HAS_GPU`, over WebGPU (see "The GPU"),
and `EACP_HAS_TEXT`, over FreeType and HarfBuzz with fonts the build embeds
(see "Text"), so `Text`, `UI` and `SVG` build as everywhere, while the
platform 2D tier, capture and the native web view are still off (see
[Build.md](Build.md)). This page is the account of what the target is, how
it is built and run, and where it behaves differently from the other
platforms; `CLAUDE.md` indexes it.

## The stance

The target is browser-first, and every decision follows from that. A program
is a guest on the browser's own event loop rather than the owner of one: by
default there is one thread, the page's, and eacp's loop is the browser's
loop. Threads are opt-in per executable (`THREADS`, see "Threads"), since
threads on the web are workers sharing a `SharedArrayBuffer`, which a browser
hands out only to a cross-origin isolated page, one served with the
`Cross-Origin-Opener-Policy` and `Cross-Origin-Embedder-Policy` headers; an
executable without threads needs no such headers and runs from any static
host. Either way the loop stays the main thread's.
Networking is asynchronous first, on the runtime's own `fetch()` and
`WebSocket`, because that is the only kind the platform has: the blocking
calls exist, but only where an executable has been linked to suspend (below).

`Platform::current()` is `OS::Web` there, `Platform::isWeb()` is true,
`architectureName()` is `"wasm32"`, and `isPosix()` is true as well, because
Emscripten's musl is the POSIX API the `-Posix` sources compile against — with
no processes, signals or dynamic libraries behind it. The top-level
`CMakeLists.txt` lets wasm32 through its 64-bit check (wasm64 is not what
browsers run by default) and includes `CMake/Web.cmake` before any target
exists, dependencies included, because every object in a web link has to be
compiled with the same exception model: `-fwasm-exceptions`, wasm's own.

## Building and running

A web build is a cross-compile with Emscripten's toolchain file, either named
directly or through `emcmake`:

```bash
cmake -G Ninja -B build-web -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF \
      -DCMAKE_TOOLCHAIN_FILE=<emscripten>/cmake/Modules/Platform/Emscripten.cmake

emcmake cmake -G Ninja -B build-web -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF
```

where `<emscripten>` is `$EMSDK/upstream/emscripten` for an emsdk install, or
`$(brew --prefix emscripten)/libexec` for Homebrew's. Node runs the tests and
the launchers, as `CMAKE_CROSSCOMPILING_EMULATOR`, which `Web.cmake` does not
look for itself: `emcmake` names it, and the toolchain file alone takes the
`node` on `PATH`. Where neither found one — an IDE started from the Dock has no
shell `PATH` — the emulator is the test node (see "Testing").

`Apps/` goes through the same capability variables there as everywhere, so
what builds is what needs no 2D tier and no socket of its own: the
three `Apps/Web` examples written for the browser, `HelloLoop`,
`HelloNetwork` and `HelloInput` (a window on a canvas printing the pointer,
wheel and key events its view receives; it never exits, so it has no ctest
entry, and `HelloInput-run` is how to try it), and six examples of every
platform, unchanged — `Console`, `ZipDemo`, `OnlineResourceDemo` and
`MachineUsage` from `Apps/Console`, `Http` and `BasicHttp`
from `Apps/Network` — and the `Apps/GPU` examples that paint no 2D
overlay: `Triangle`, `TriangleGen`, `RotatingTriangle`, `Teapot`,
`ComputeParticles`, `ComputeImage`, `Paths`, `PathCoverage`, `Texture`,
`Maze`, `Sprites`, `Clipping`, `StreamingStress`, `TextureAtlas` and
`HotReloadGPU` in a window, and `Compute`, `AsyncCompute`, `CpuCompute` and
`PathBench`, which compute and exit — and with text, the component tier: every
`Apps/UI` example, `Apps/SVG`, the `Apps/Graphics` component apps (`GUI`,
`TaskBoard`, `Todo`, `KeyInspector`, `MenuBarApp`, `CursorShapes`; not
`EmbeddedViewDemo` or `TrayApp`, which a page has no shell for) and the glyph
examples `GlyphAtlas`, `VariableFont` and `ShaderWarmUp`. The servers, TCP and
IPC examples are behind `EACP_HAS_SOCKETS` and `Apps/Plugins` is never added.
Every one of them but the `Apps/Web` three and `HotReloadGPU` is a gallery
demo (`eacp_add_demo`): a windowed one is compiled into the web's `Gallery`
and every `CONSOLE` one into `ConsoleGallery`, which links the nested pump
and so needs JSPI even for `Console` and `ZipDemo`, which do not block; each
is run as `<gallery>.html?arg=--demo&arg=<demo>` ([Build.md](Build.md),
"Example gallery"); a windowed `NESTED_PUMP` demo has no gallery on the web
and is a configure error. The Gallery is one-thread, so a `WEB_THREADS` demo
is also built as `<demo>Threads`, an app of its own linked `THREADS` and left
out of `web-gallery`: `ParallelFractal` (`Apps/UI`), a fractal split across a
`ThreadPool` beside a spinner and a frame-time strip, whose panel says which
mode it is in and how to run the other —
`cmake --build build-web --target web-gallery-run` (pick ParallelFractal) for
one thread, `cmake --build build-web --target ParallelFractalThreads-run` for
threads. An app joins the web
by being an `eacp_add_app`, the same call that makes it everywhere else, and
on the web produces `<app>.js`, with the wasm inside it (or beside it as
`<app>.wasm`, see `EACP_WEB_SINGLE_FILE` below); its CMake has no web branch:

```cmake
eacp_add_app(HelloLoop Main.cpp
        DESCRIPTION "callAsync, callAfter and a Timer on the page's own loop.")
target_link_libraries(HelloLoop PRIVATE eacp-core)
```

Under Emscripten `eacp_add_app` calls `eacp_web_executable` itself, handing
it the four keywords only that branch reads — `NESTED_PUMP`, `CONSOLE`,
`THREADS` and `COMPANION <script.mjs>` — while `DESCRIPTION` is a general one, kept on every
platform as the target's `EACP_APP_DESCRIPTION` property, whose readers so far
are the app's page and the gallery. A plain `add_executable`, which the test harnesses are, calls
it directly.

`eacp_web_executable(<target> [NODE_FILESYSTEM] [NESTED_PUMP] [CONSOLE]
[THREADS] [NO_GALLERY] [DESCRIPTION <text>] [COMPANION <script.mjs>]
[ARGUMENTS <arg>...])` gives it the link options every
web executable shares (`eacp_web_link_options`): `-sALLOW_MEMORY_GROWTH=1`, a
1 MB stack (`-sSTACK_SIZE=1MB`) and `-sEXIT_RUNTIME=1`, so the runtime exits
with the code `Apps::quit` or `main()` gives it, and `CMake/Web/UncaughtException.js`
as a `--post-js` (below, "Uncaught exceptions"). `NODE_FILESYSTEM` adds
`-sNODERAWFS=1`, node's own file system under the program, which makes the
executable node-only; the test suites link that way, an app does not, and
gets `CMake/Web/PersistentStorage.js` as a `--pre-js` instead (see "Files"). Every
other executable but a `THREADS` one, harnesses included, is linked `-sSINGLE_FILE=1` while
`EACP_WEB_SINGLE_FILE` is on (the default): the wasm is embedded in the `.js`
as UTF-8 text (Emscripten's binary encoding: Teapot's debug `.js` is 13%
larger than its `.js` and `.wasm` were, where base64 would add a third), so
the page loads only its own scripts and fetches nothing, and runs from a `file://`
URL. The script must then be read as UTF-8:
the pages say `<meta charset="utf-8">`, which a classic script inherits, and
`Launch.mjs` serves `.js` with `charset=utf-8`. `OFF` keeps the `.wasm` beside
the `.js`, which a page can fetch only over http. The node-only suites and
`GPUTests` (which runs in headless Chrome but is not an `eacp_web_executable`)
keep their `.wasm` either way.
`NESTED_PUMP` links `eacp-core-nested-pump` (see "The nested pump"), which is
how an example that blocks in `main()` — `OnlineResourceDemo`, `Http`,
`BasicHttp` — runs unchanged, at the price of needing JSPI. `THREADS` links
`eacp-web-threads` and `-pthread` (see "Threads"); it is a configure error
with `EACP_WEB_ATOMICS` off.

What else an app is follows from what it links, read once its links are all
made (`eacp_web_links_target`, which walks `LINK_LIBRARIES` and
`INTERFACE_LINK_LIBRARIES` through every target reached, aliases resolved and
generator expressions skipped). One that links `eacp-gpu` is a WebGPU app: its
headless runs give Chrome its GPU (`Launch.mjs --webgpu`, which otherwise
passes `--disable-gpu`), and its ctest entries also fail on a `WebGPU: ` line,
a validation error the device reported. One that links no `eacp-graphics` is
a console app, which prints rather than draws; `CONSOLE` says so of one that
does link it and opens no window, as the GPU examples that compute and exit
do, since `eacp-gpu` links `eacp-graphics`. `DESCRIPTION` (else the
`eacp_add_app` one) and `NO_GALLERY` (a test harness) are for the page and
the gallery (below, "The host page"). An app's build output is the `.js` (and
the `.wasm` beside it when not single-file) and its own `<app>.html`, which
runs it; a deployer may equally write a page of their own that defines
`Module` and loads the `.js`.

An executable that can run in a browser also gets one launcher target,
`<app>-run`, not part of `all`: it builds the app and opens its `<app>.html`
in the default browser. It is `CMake/Web/Launch.mjs`, plain node with no
packages. A single-file app with no `COMPANION` is opened as a `file://` URL
(`open` mode) and the target returns at once: no server, and the output and
exit code stay in the page. One with a companion, a `THREADS` one, or any
app with `EACP_WEB_SINGLE_FILE` off, goes through `browser` mode, which serves the
app's directory on a loopback port, opens the page from there and relays the
page back to the terminal (below). The same script has a `node`
mode, which runs the app under node, and a `headless` mode, which does what
`browser` does in the headless Chrome named by `--chrome` (the ctest entries
pass `EACP_WEB_CHROME`), failing with 124 if the app has not exited within
120 s, and at once with no Chrome; `--run-for <seconds>` is for a windowed
app that never exits instead (see "Testing"). `--isolated` adds
`Cross-Origin-Opener-Policy: same-origin` and
`Cross-Origin-Embedder-Policy: require-corp` to every response, which a
`THREADS` app needs; `eacp_web_launch_command` passes it to the browser modes
of a target with `EACP_WEB_THREADS` set. No target runs those two; the app's ctest
entries do (see "Testing"), and by hand, from the app's build directory, they
are

```bash
node CMake/Web/Launch.mjs node <app>.js [--companion <script.mjs>] [-- <args>...]
node CMake/Web/Launch.mjs headless <app>.js --chrome <chrome> [--isolated] [-- <args>...]
node CMake/Web/Launch.mjs open <file.html>
```

with `CMake/Web/Launch.mjs` given by its path in the source tree. `open`
hands the file's `file://` URL to the platform's opener (`open`, `cmd /c
start`, `xdg-open`) and exits, 1 when the opener could not start; which
program shows it is the one the system has for `.html`, normally the default
browser. In the
browser modes it serves the app's directory as static files and a page that
hands the program its arguments through `Module.arguments`, relays
every line it prints and its exit code back to the launcher, and exits with
that code — so the browser run prints what the node run would. The launcher
keeps relaying for 1 s after the page reports its exit, and a later non-zero
code (an abort's 1) overrides an earlier 0, so something that runs after the
exit still fails the run; every browser run takes about a second longer for
it. An app that
never exits is served until the launcher is interrupted. `COMPANION` names a
node script started first as `node <script> serve`, whose printed `baseUrl` is
appended to the app's arguments; that is how `HelloNetwork` gets the test
server it talks to. `eacp_web_executable` keeps `COMPANION` and `ARGUMENTS` as
the target's `EACP_WEB_COMPANION` and `EACP_WEB_LAUNCH_ARGUMENTS` properties,
which are read when a launch command is made: for `<app>-run`, by a call
`eacp_web_executable` defers to the end of the app's directory, so the app's
links are known (or of `EACP_WEB_FINISH_DIRECTORY`, when its caller sets it:
the example gallery, linked from the module directories added after its own,
defers to the end of `Apps`), and by `eacp_web_add_app_tests` for the ctest entries (see
"Testing"), which `Tests/` makes after `Apps/`. They are therefore given to
`eacp_web_executable`; a property set on the target afterwards reaches only an
`eacp_web_add_app_tests` called after that.

## The host page

Every executable that can run in a browser gets a page of its own,
`<app>.html` beside its `<app>.js`, harnesses included
(their `<app>-run` opens it). It is `CMake/Web/Host/app.html` with the app's
settings written in at the end of the app's directory, when its links are
made and so its `webgpu` and `console` flags can be read off them: a deferred
call fills the `@EACP_WEB_PAGE_NAME@`, `@EACP_WEB_PAGE_DESCRIPTION@` (both
HTML-escaped) and `@EACP_WEB_PAGE_CONFIG@` placeholders with
`string(CONFIGURE ... @ONLY)` and writes the result with `file(GENERATE)` to
`$<TARGET_FILE_DIR>`, so a multi-config generator gets one per configuration.
The config is the JSON object `{name, page, script, description, webgpu,
jspi, console, threads, singleFile, companion, arguments, demos}`
(`singleFile` false for a `threads` app), written into the page as data, a
`<script type="application/json" id="eacp-config">`; its strings escape `<`,
`>`, `&` and `$` as `\u` escapes so nothing filled in can close that element
or read as a generator expression; `script` and `page` are generator
expressions added after the escaping. The page holds no code of its own: it
loads `eacp-app.js`, `CMake/Web/Host/app.js` written beside it once per output
directory, which parses the config and runs the app. The template and the
script are `CMAKE_CONFIGURE_DEPENDS`, so editing either reconfigures. CSS
inline, no bundler and no package; light and dark follow
`prefers-color-scheme`.

The page shows the app's name, description and badges (WebGPU, JSPI,
console, threads, a companion), checks what the app needs before loading it —
WebGPU (`navigator.gpu`) for a `webgpu` app, JSPI (`WebAssembly.Suspending`)
for a `jspi` one, `crossOriginIsolated` for a `threads` one, naming the two
headers and `<app>-run` — and says so instead of loading when the browser lacks it, as it
does when opened from `file://` with its `.wasm` in a file of its own
(`singleFile` false), which it could not fetch. It then
sets `Module` (`arguments`; `canvas`, a canvas filling the page under the
header; `print` and `printErr` into an output pane; `onExit` and `onAbort`
into a status line) and loads `<app>.js`. A `webgpu` app that starts without a
device, as when the browser has no adapter, still runs `main()`, but the
status line gives the reason, and keeps it when the app exits. The app's first
window takes that canvas, as any page canvas (see "Windows, views and input"):
the canvas is hidden until it is claimed, so a console app shows its output pane alone, and
a window's app gets the canvas with the pane as a strip beneath it. The
page's CSS sizes the canvas with `!important`, so the page, not
`Window::setSize`, is the window's size, read back through the
`ResizeObserver`. A second window appends its own canvas below. The window
title is the page's `document.title`, which the runtime sets. Query
parameters: `arg`, one argument each, replaces the default arguments when any
is given; `gallery=1` shows "← Examples", a link to `../index.html`, which
the gallery's list adds (a parameter rather than a probe for the list, so a
page opened alone, from `file://` included, makes no request to find out);
`force=1` runs an app with a companion server (`HelloNetwork`), which a
static host cannot have, and which the page otherwise refuses with a "Run
anyway" button; and `relay=1`, which `Launch.mjs` adds, posts every line and
the exit code to `POST /events`, exactly as the launcher's own page does.

Nothing else in the page or the runtime needs http. Opened from `file://`
the page's origin is `null`, which changes two things only: Chrome counts
`file://` as a secure context, so `navigator.gpu` and JSPI are there as over
http, and a `fetch()` to another site is a cross-origin request from `Origin:
null`, which the server's CORS must allow (`httpbingo.org`, which `Http` and
`BasicHttp` use, echoes the origin, `null` included).

Each app is a page of its own because nothing else would hold: the `.js` is
not built `-sMODULARIZE`, so the runtime and every JS library keep their
state on the one global `Module`, and `-sEXIT_RUNTIME=1` with `quit()` ends
that runtime for good. A page is a fresh global and a restart is a reload.

`eacp_web_executable` records every app it is given in the global property
`EACP_WEB_GALLERY_APPS` (unless `NO_GALLERY`, or `THREADS`, since the folder
is for any static host and those send no isolation headers), and a call deferred to the end
of the top-level configure (`cmake_language(DEFER)` in `Web.cmake`) writes
the manifest and the list page and adds two targets, neither part of `all`:

- `web-gallery` builds every listed app and lays out `<build>/web/` as a site
  that opens from `file://` or any static server as it is: `index.html` with
  its `eacp-index.js` (`Host/index.js`), `apps.json`, and `<app>/<app>.html`
  with its `.js`, `eacp-app.js` (and `.wasm`, when not single-file) for each
  app. Each entry of `apps.json` is the page's config
  object, `page` and `script` relative to the gallery and `companion` the
  script's file name, empty for none. `index.html` is `Host/index.html` with
  the same manifest written into its `@EACP_WEB_GALLERY_MANIFEST@` (a
  `<script type="application/json" id="eacp-manifest">`) the way an app page
  gets its config, so it fetches nothing; it lists the apps as cards
  linking to `<page>?gallery=1`, a gallery executable (`Gallery` and
  `ConsoleGallery`, [Build.md](Build.md), "Example gallery") as one card per
  demo linking to `<page>?arg=--demo&arg=<demo>&gallery=1`, whose page then
  shows the demo's name and description from its config's `demos` (one with
  no demos is not listed), and under `file://` with any app not
  single-file it says to serve the folder instead. `apps.json` is kept for
  tooling. The target first removes whatever in the folder it no longer
  writes — an app no longer listed, the `.wasm`s after `EACP_WEB_SINGLE_FILE`
  is turned on (`CMake/Web/PruneGallery.cmake`, against a file list written at
  configure) — so the folder is always the current layout.
- `web-gallery-run` builds that and opens `<build>/web/index.html` in the
  default browser (`Launch.mjs open`) and returns: no server. With
  `EACP_WEB_SINGLE_FILE` off the apps then cannot load, and the folder is for
  a static server.

`<app>-run` in `browser` mode serves the app's directory alone and sends `/`
to `<app>.html?relay=1`, with an `arg` for each argument it was given (the
companion's URL included) and `force=1` when it started a companion; so it
needs no `web-gallery`, and the terminal still sees the output and exits
with the app's code. `headless` mode, the ctest entries' path, keeps the bare
page (`pageFor` in `Launch.mjs`), which sets no `Module.canvas`:
`WebWindowHarness` checks the windows' own canvases, and its runs are
unchanged.

## Run, quit, and the loop

`Threads/EventLoop-Web.cpp` is the loop. `callAsync` queues the work and
schedules one drain on a later turn of the browser's loop
(`emscripten_set_immediate`); `callAfter` keeps every pending callback in one
ordered map and arms a single JS timeout for the nearest deadline, which hands
what is due to `callAsync` — one timeout rather than one per callback, which
would let node fire two close deadlines out of order — so there is no
scheduler thread (`Threads/CallAfter.cpp` is not built there); a `Timer` is the
page's `setInterval` with each tick queued the same way, one at a time: a tick
already queued absorbs the intervals that pass before it runs, and one queued
when the timer is destroyed does nothing (`Threads/Timer-Web.cpp`).
`isMainThread()` is always true in a one-thread executable. In a `THREADS` one
it asks Emscripten for the main runtime thread until that thread has called it
once, then compares with the remembered thread. Naming a thread, setting its
priority and asking for realtime do nothing (`Threads/ThreadUtils-Web.cpp`).
A worker's `callAsync`, `callAfter`, `quit()` and `stopEventLoop()` are handed
to the main thread (see "Threads"), whose state the loop is.

The interval and the timeout are the plain JS `setInterval` and `setTimeout`,
not `emscripten_set_interval` and `emscripten_set_timeout`, because those hold
a runtime keepalive. `quit()`'s `emscripten_force_exit` zeroes the keepalive
count, so a timer cleared during static destruction afterwards — a static
`Timer`, or the network's transfer checker while a fetch is in flight — would
assert and abort the exit; and a pending `callAfter` would hold the runtime,
and with it a node process, alive after `main()` returned with no loop. Neither
needs a keepalive of its own: a tick or a due callback only reaches
`callAsync`, whose queue runs only under a loop, and every loop that outlives
`main()` holds the runtime alive itself.

Unless the executable links `eacp-core-nested-pump` (below),
`EventLoop::run()` does not return: it unwinds the stack back to the browser as
an exception would, with the runtime kept alive
(`emscripten_exit_with_live_runtime`). The destructors of the locals of every
frame from `main()` down to `run()` run before the app is constructed on a
later turn, a `catch (...)` around the call does not stop the unwinding, and
nothing after `run()` executes. `Apps::run<T>()` still constructs the app on
the loop's first turn; what it does after its loop elsewhere — destroy the
app, run the shutdown pass (`App/Shutdown.h`: app-scoped objects, the shared
`ThreadPool`'s stop), stop the `callAfter` timers, return the value — is done by `quit()` instead: it schedules a turn that does the same and
exits the runtime with the return value (`emscripten_force_exit`). `run(func)`
and `runConsole` work the same way, since both quit once their callback
returns. In an executable that links the nested pump, `run()` returns after
`quit()` as it does elsewhere.

So `main()` must hold nothing in a local that the app needs, and a callback
must not refer to `main()`'s locals or to the arguments of a function that
called `run()` — `run(func)` and `runConsole` copy their callbacks for exactly
this reason (`App/App.cpp`). State lives in the app struct, in what a callback
owns by value, or in statics, which stay alive with the runtime. With no loop
at all — before one starts, or after `quit()` — deferred work stays queued, as
it would in a queue nothing pumps, until a loop starts.
`attachCurrentThreadAsMain()` does nothing, since a page has no host loop to
attach to, and `detachCurrentThreadAsMain()` runs the shutdown pass and then stops the
`callAfter` timers, as on the platforms with no hosted loop
(`EventLoop-Default.cpp`). `stopEventLoop()` ends the innermost `runFor` and
never the root loop, as on Windows, and `stopProcessRootLoop()` does nothing: a
page has one eacp copy.

## The nested pump

A nested pump — `runEventLoopFor`, `runEventLoopUntil`, and what waits on
them, `Async::waitFor` and the blocking network calls — waits for the loop
from inside a call, which the browser's main thread cannot do. It can only
suspend: JSPI (`-sJSPI`, an engine's `WebAssembly.Suspending`) parks the wasm
stack on a promise while the browser carries on, and resumes it when the
promise resolves. Only an executable linked with `-sJSPI` can do that, so the
capability is an object library, `eacp-core-nested-pump`
(`Threads/NestedPump-Web.cpp`), which carries the flag in its link options and
replaces four weak "cannot suspend" functions in `eacp-core`
(`Threads/EventLoop-Web.h`). One `eacp-core` serves both kinds of executable.

Linked, `run()` and `runFor()` are real loops, as elsewhere: each drains the
queue and suspends until woken or out of time, and `run()` returns after
`quit()`. While a pump is suspended, the browser's callbacks — a `fetch()`
chunk, a timer — still enter the program, but they only queue work and wake
the pump; the queue drains in the pump, never under it. A `quit()` ends the
pumps already on the stack, and a pump started after it still waits for its
own work, so a blocking call — `httpRequest`, `OnlineResource::fetch`,
`Async::waitFor`, `runEventLoopUntil` — made after `quit()` inside a nested
pump completes, as on Linux and macOS (Windows posts `WM_QUIT` again, so there
it does not). Not linked,
`runFor(0)` drains what is queued and returns, and any positive timeout prints
an error naming `eacp-core-nested-pump` and throws `std::logic_error`: a direct
nested pump is the executable's mistake. What waits on one keeps its own
contract instead, as in a handler (below): `canWaitForEventLoop()` is false
everywhere in such an executable, so `runEventLoopUntil`, `flushMessageThread`
and `Async::waitFor` make one `runFor(0)` pass and never hand it a positive
timeout, and the blocking network calls fail with their usual message.

Only `main()` is a JSPI promising export, so only `main()`'s stack can
suspend. Every other way in — a DOM event, an animation frame (and so a
`View`'s `mouseDown`, a `GPUView`'s render from `requestAnimationFrame`), a
timeout, a promise callback — runs on a stack of its own, where suspending
throws a `SuspendError` that aborts the program. `eacpWebCanSuspend()` answers
for the code running rather than for the executable: true from the start,
false while `main()` is suspended (which is exactly when anything else can run
on the main thread) and once it has returned (a `postRun` clears it).
`Threads::canWaitForEventLoop()` reports it. In a handler, a blocking call is
refused and the handler carries on: `runFor` with a positive timeout prints
once that the wait is skipped, drains what is queued and returns false;
`runEventLoopUntil` makes one `runFor(0)` pass and returns whether the
predicate then holds; `flushMessageThread` makes
one `runFor(0)` pass, which runs everything posted before it, and so still
returns true; `Async::waitFor` makes the same pass and throws
`AsyncError` unless the value is then there; the blocking network calls fail
at once with their usual message; and the GPU waits take the path an
executable without the pump takes. Work handed on with `callAsync` (a `Timer`,
`callAfter`, a `DisplayLink` tick, an HTTP reply all arrive that way) runs in
the pump on `main()`'s stack and can still block. Making every entry point a
promising export instead was ruled out: a handler suspended in the middle of a
DOM event cannot `preventDefault` it any more, and the browser would deliver
the next event into a program whose previous handler has not returned.
`BrowserCallbackTests-Web.cpp` (`CoreTests`), `AnimationFrameTests-Web.cpp`
(`GraphicsTests`) and `WebHttp/aBlockingRequestFromABrowserCallbackFails` are
the cases.

The test suites link it, because their cases are blocking code that runs
unchanged on every other platform. An app does not by default: an app on the
web is written against callbacks anyway, and without JSPI it runs on any engine
with wasm exceptions, rather than only on one that has JSPI. An example
written blocking for the other platforms opts in with
`eacp_add_app(<app> ... NESTED_PUMP)` (`eacp_web_executable(<app>
NESTED_PUMP)` for a plain executable); its launcher and ctest entries then
run under the test node (`EACP_WEB_TEST_NODE`) rather than the emulator, since
`Launch.mjs node` runs the app under its own node.

## Uncaught exceptions

A C++ exception nothing catches ends a native program in `std::terminate`.
Emscripten hands one that leaves `main()` or a callback to its `quit_`, which
under node exits non-zero but in a page only throws it on; and a `main()`
linked with the nested pump runs as a promise, so in a page the throw became
an unhandled rejection, no exit was reported and the runtime stayed alive.
`CMake/Web/UncaughtException.js`, a `--post-js` every web executable links
through `eacp_web_link_options`, wraps `quit_` so that a C++ exception reaching
it calls `abort()` with the exception's type and message instead: it prints
`Aborted(uncaught exception: std::runtime_error: <what>)`, calls
`Module.onAbort` (which a page, `Launch.mjs`'s included, takes as exit code 1)
and ends the run at once, under node and in a page alike. The type and message
come from Emscripten's `getExceptionMessage`, which a Debug build exports; a
Release build prints `uncaught exception` alone. `ThrowFromMainHarness`
(`Tests/Core/ThrowFromMainHarness-Web.cpp`) is the regression check.

## Threads

A web executable has one of two thread modes, picked at link time the way the
nested pump is, from one `eacp-core`. `EACP_WEB_ATOMICS` (on by default)
compiles every web object, dependencies included, with `-matomics
-mbulk-memory`, and `eacp-core` carries the flags (and `-fwasm-exceptions`)
as interface options for a consumer's own objects: `wasm-ld` refuses a
shared-memory link with any object built without them, while a one-thread
link takes them, atomics on unshared memory being valid wasm. `eacp-core`
then defines the one-thread answers weakly
(`Threads/WebThreadMode-NoThreads-Web.cpp`, behind
`Threads/WebThreadMode-Web.h`), and `eacp-web-threads`
(`Threads/WebThreadMode-Threads-Web.cpp`), an object library, replaces them
and links `-pthread -sPTHREAD_POOL_SIZE=<EACP_WEB_PTHREAD_POOL_SIZE>`
(default 4). An app opts in with `THREADS` on `eacp_add_app` or
`eacp_web_executable`, which links it, sets the target's `EACP_WEB_THREADS`
property, and is a configure error with `EACP_WEB_ATOMICS` off.

`Platform::hasThreads()` is therefore not `constexpr`: on the web it returns
`Platform::webHasThreads()`, which the link decides, and `Thread::start`,
`launch`, `ThreadPool`, `BuildRunner` and `GPU::ShaderWarmUp` ask it at run
time. Code that would start a thread asks it rather than `isWeb()`.

A `THREADS` executable has real `Thread`s and pool threads, each an
Emscripten pthread on a worker. The loop stays the main thread's: a worker's
`callAsync`, `callAfter`, `quit()` and `stopEventLoop()` are handed to the
main runtime thread through `emscripten_proxy_async` and run on a later turn
of its loop. Under node, where workers do not keep the process alive, `run()`
holds the main thread open with a referenced interval until the runtime
exits. Its `SharedArrayBuffer` needs a cross-origin isolated page, so such an
executable is never `-sSINGLE_FILE` (no `file://` page is isolated) and
must be served over http with `Cross-Origin-Opener-Policy: same-origin` and
`Cross-Origin-Embedder-Policy: require-corp` (`<app>-run` and the ctest
entries do, through `Launch.mjs --isolated`; the host page refuses to load
it otherwise). Its limits, and what a `THREADS` app does about them:

- Only `EACP_WEB_PTHREAD_POOL_SIZE` workers are started with the runtime, and
  a browser's main thread cannot start another without yielding to its loop.
  `ThreadPool::defaultThreadCount()` still follows `hardwareConcurrency()`,
  so a pool, or `Thread`s, wanting more than the pool size can stall until
  the main thread yields, or hang if it waits for them first. An app sizes
  its pool to the prestarted workers instead: `eacp-web-threads` gives its
  consumers the compile definition `EACP_WEB_PTHREAD_POOL_SIZE`, which
  `ParallelFractal` takes as its pool's ceiling.
- Blocking waits on the browser's main thread — `ThreadPool::waitUntilIdle`,
  `Thread::join`, a mutex or condition variable another thread holds — are
  allowed (Emscripten's `ALLOW_BLOCKING_ON_MAIN_THREAD` defaults to on and
  eacp leaves it), but a browser's main thread cannot `Atomics.wait`, so they
  busy-wait, with a one-time "Blocking on the main thread is very dangerous"
  console warning in a build with assertions. While it spins the main thread
  runs no proxied work and starts no worker, so a wait on either deadlocks. An
  app never blocks the main thread: it waits through the loop
  (`onMainThread`, `callAsync`) instead.
- `EACP_HAS_THREADS` stays off for the whole web build, so `MutexTests`,
  `ThreadTests`, `ThreadPoolTests` and the network's threaded paths are not
  built for it, `THREADS` executables included.

A one-thread executable, the default:

- `Thread::start` prints once that the platform has no threads and runs
  nothing; the thread is never joinable and never realtime.
- A `ThreadPool` has zero threads whatever its options ask for
  (`defaultThreadCount()` is 0). Its queue runs on the main thread instead,
  one task per loop turn so the loop keeps turning between them, with
  `onMainThread` and `onCancelled` delivered as elsewhere. `waitUntilIdle` and
  `TaskGroup::wait` run the queue — or only the group's tasks — inline on the
  calling thread, delivering the main-thread callbacks as they go; one that
  finds outstanding work with nothing left in the queue to run (a group
  waiting on its own running task) returns false at once, since nothing else
  could finish it. Code running inside a pool task counts as a thread of that
  pool, as on the others: `isPoolThread()` is true there, `waitUntilIdle` and
  `stop` from inside a task assert, and `waitUntilIdleFor` returns false. A
  `TaskGroup` destroyed while its task runs, or from its own callback, is safe
  and drops that task's `onMainThread`.
- `Processes::runAsync`, `BuildRunner`, `Rpc`'s worker-thread commands and
  `GPU::ShaderWarmUp` run their job on a later turn of the loop through
  `callAsync`. For the first two that job is a launch, which fails on the web
  (below); a warm-up compiles its whole set in that one turn, so nothing is
  ever in flight for a prepare to wait on.
- The network's async calls and `OnlineResource` are not on a worker at all:
  they sit on the browser's asynchronous clients.

`EACP_HAS_SOCKETS`, also off on Emscripten, is the other half: a wasm program
opens no socket of its own and cannot listen. It leaves out
`HTTPServer/`, `TCP/`, `IPC/`, `WebSocket::Server`, the `eacp-network-json`
target and the HTTP and IPC RPC transports, and is a PUBLIC compile definition
on `eacp-network` that the `Network.h` umbrella reads to leave those headers
out. The execution glue every RPC transport shares (`Rpc/AsyncCommand.cpp`)
still builds, since the WebView page bridge sits on it.

## Networking

The HTTP client is `fetch()` (`HTTP/Http-Web.cpp` with `Http-Web.js`, a JS
library `eacp-network` adds to every link): one fetch per transfer, its body
read chunk by chunk into the response or straight into a file, and its end
handed to the loop through `callAsync`. A `Timer` alive only while transfers
are checks every 50 ms for `DownloadProgress::cancel` and the three time
limits. `asyncRequest` and `asyncDownload` (`HTTP/HttpAsync-Web.cpp`) start a
transfer and return; there is no worker, only the registry that lets
`cancelAllAsyncRequests` keep a reply from being delivered. These are the way
in on the web. A streamed transfer (`startWebStreamingRequest`, under
`asyncStreamingRequest` and the blocking `performStreaming`) posts the head and
each chunk the reader yields to the loop instead of keeping them, so they
arrive in order before its end, never inside the JS that read them; the
blocking form drops any still queued once its wait has ended.

The blocking calls — `httpRequest`, `Request::perform`, `downloadTo`,
`downloadFile` — wait for the same transfer in a nested pump, so they work in
an executable linked with `eacp-core-nested-pump`, on `main()`'s stack, and
otherwise return at once with a `Response` whose error says to link it, not to
block in a handler the browser calls, or to use the async calls.
`OnlineResource::fetch`, the blocking tier, throws instead, with the same
message. `OnlineResource::start` and `fetchAsync` work everywhere: the fetch is
split around its download behind one seam (`OnlineResourceInternal.h`), which
`OnlineResource-Threaded.cpp` runs on a worker thread on every other platform
and `OnlineResource-Web.cpp` runs as the preparation at once, the browser's
asynchronous download, and the unpacking and installing on the main thread
when it lands — a large `.zip` is unpacked in one turn of the page's loop.

What `fetch()` changes, most of it written into the public headers too:

- **CORS.** In a browser a server on another origin answers only if it sends
  CORS headers, and only the response headers it exposes
  (`Access-Control-Expose-Headers`) are seen. Node applies neither rule.
- **Headers the runtime owns.** `Host`, `Content-Length` and `Connection` are
  the runtime's own, and a request's are dropped. A `User-Agent` is sent only
  when the app sets one (`setDefaultUserAgent`, or the header); otherwise the
  request carries the browser's or node's own. A browser may drop one a
  request sets (Chrome) or send it (Firefox), which on another origin needs a
  CORS preflight the server must allow.
- **Redirects.** Followed, the limit is the runtime's (20), which `fetch()`
  cannot lower, so any positive `maxRedirects` means 20; `maxRedirects = 0`
  still fails on the first redirect. With `followRedirects` off a browser
  returns an opaque redirect with no status and no headers, so the request
  fails with an error saying so; node returns the 3xx itself.
- **Connect timeout.** `fetch()` reports no connect event, so
  `connectTimeout` bounds the wait for the response headers, as on Apple;
  `idleTimeout` counts from the last body chunk.
- **Encoding.** The body arrives decoded, so under a `Content-Encoding` the
  declared length says nothing about it: progress has no total, and
  `maxResponseSize` is checked as the bytes arrive rather than up front.
- **Cache.** `IgnoreLocalCache` is `cache: "no-store"`; `UseLocalCache` is the
  browser's own HTTP cache.
- **Uploads.** A `bodyFilePath` is read whole into memory before the request
  goes, rather than streamed.
- **Parallel chunks.** `parallelChunks` is ignored: a download is one stream,
  since the chunks are threads (`HTTP/HttpParallel.cpp`, built only where
  there are threads).

`WebSocket::Connection` is the runtime's own `WebSocket`
(`WebSocket/WebSocket-Web.cpp` with `WebSocket-Web.js`), which does the
handshake, the framing, the pings and the closing handshake itself; eacp's one
state machine (`WebSocket.cpp`) sits above it as on every platform, and
`isSupported()` is true. What a script's `WebSocket` cannot do is decided
here: it takes no headers, so a connection given any reports an error and
closes with 1006 instead of opening; a browser lets a script close only with
1000 or 3000–4999, so any other code goes as 1000; `maxMessageSize` is
checked once a message has arrived whole, since the runtime reassembles it
first; and text is sent as a string, so text that is not valid UTF-8 goes out
with each invalid sequence replaced by U+FFFD. `connectTimeout` is a JS timer
beside the socket. The closing handshake's bound, `closeTimeout`, is a
`callAfter` on every platform, holding the connection's endpoint weakly, with
no thread of its own.

Both JS libraries register an exit callback with the runtime (`addOnExit`):
`Http-Web.js` aborts every live fetch and `WebSocket-Web.js` releases every
socket. An `Apps::quit()` with an `asyncRequest` or a `WebSocket::Connection`
still in flight therefore exits cleanly with the app's code, under node and in
a page, and nothing calls into the exited runtime afterwards.

## Windows, views and input

`EACP_HAS_DRAW` is on, and `eacp-graphics` builds on the Linux-neutral seam
Android already reuses (see [Linux.md](Linux.md)): `View/View-Linux.cpp` keeps
the per-view records and syncs them, `Window/LinuxWindowNative-Linux.cpp` is
the option-derived toplevel state (`LinuxWindowState`: constraints, `resizeTo`,
activation, host visibility), `Window/HeadlessWindow-Linux.cpp` is the
surfaceless window, and the pointer state machines — the click count and its
slop, a frame's scroll, the cursor shape — are `Window/PointerTrackers.{h,cpp}`,
split out of `LinuxInput-Linux` for both to share (`KeyRepeat` and the xkb
keymap stay Linux's: the browser repeats keys itself and names their text).
`Path` is the recorded geometry Android and Linux have, and the PNG/JPEG codec
is desktop Linux's over stb (`Image/Image-Linux.cpp`). Menus, the tray, global
hot keys and layers are the Linux stubs, `GameInput`'s gamepads are the
browser's (below), and `EmbeddedView` and `NativeChildSurface` are not
built, as on Android: a page has no foreign native view to embed in.

What is the web's own is in `-Web` files, with the DOM half in one JS library,
`Window/Window-Web.js`, that `eacp-graphics` adds to every link:

- **A window is a `<canvas>`** (`Window/Window-Web.cpp`). The first window
  takes the page's own canvas when the page set `Module.canvas`, as
  Emscripten's shells and each app's `<app>.html` do; every other window, and the first when there is
  none, makes a canvas of its own, appended to the body inside a
  `<div style="position: relative">` of its own (the containing block its view
  canvases are placed in, below), hidden until shown,
  and removed when the window is destroyed. A canvas gets an id when it has
  none (`eacp-canvas-<n>`), a `tabindex` so it takes keyboard focus, and
  `touch-action: none`. The window's size is the canvas's CSS size in points;
  its backing store (`width`/`height`) is that times `devicePixelRatio`, set by
  the window on every resize and scale change. A canvas's layout changing
  under it — the page's CSS on a page canvas, full screen — is read back
  through a `ResizeObserver` and applied as a resize with no constraint, the
  page's layout being the authority; a page canvas that already has a layout
  when the window takes it keeps that size, taken while the window is built,
  so no resize follows. The content view is therefore laid out again a turn
  after it is set, as AppKit lays a window out before its first display, so a
  tree an app finishes building after its window (children laid out in the
  content's `resized()`) is laid out on either kind of canvas.
  `setSize` writes the CSS size.
  `setVisible` is `display`, `setTitle` the document's title and the canvas's
  `aria-label`, `setFullScreen` `requestFullscreen()` on what holds the canvas
  — an owned canvas's `<div>`, a page canvas's parent — so its view canvases
  come along, with the canvas stretched to fill it meanwhile (granted only
  inside a user gesture; `isFullScreen` follows `fullscreenchange`),
  `setMouseLocked`
  the Pointer Lock API, and minimise, maximise and `setPosition` keep the
  value and do nothing else. `Window::getHandle()` is the canvas's selector as
  a `const char*`. No close request ever comes from a page.
- **Headless.** With no `document` — under node — or with
  `getAppEnvironment().headless`, a window is the Linux headless native: laid
  out, sized and positioned, never shown, with no surface.
- **Input.** The canvas's pointer events (`pointerenter`/`leave`/`move`/`down`/
  `up`/`cancel`, captured on press so a drag continues outside it), `wheel`
  (non-passive, its default prevented), `keydown`/`keyup`, `focus`/`blur` and
  `contextmenu` (prevented, so the right button reaches the view) are forwarded
  to `eacp_web_window_*` exports and dispatched at once, from inside the
  browser's event, which is how a key a view kept prevents the page's default
  action (Tab, Space, the arrows) and one every view passed on does not. A
  pointer event carries every button held, so each change of that set is a
  press or a release of its own. Positions are CSS pixels from the canvas's
  top-left, which are points. Presses go through the shared click counter
  (400 ms, 5 points), a move with a button held is a drag carrying its delta,
  and the CSS cursor follows the shape of the view under the pointer. A wheel
  event in pixels (`deltaMode` 0, what Chrome reports even for a notched
  wheel) is a precise delta in points; lines and pages are notches, a page
  counting ten; the sign is flipped into `MouseEvent::delta`'s. The seat is
  the mouse's and a pen's: a finger (`pointerType` `touch`) is a `TouchEvent`
  of its own, as on iOS and Android, through `View::dispatchTouchEvent`, its id
  the `pointerId` plus one, its radius from the contact's `width` and
  `height`, its tap count by the click counter's rule (`TapCounter`, shared
  with Android); a view that takes no touches gets the first finger down as
  the left button with `fromTouch` set, a drag carrying its delta. A finger
  is followed from `pointerdown` to `pointerup` or `pointercancel`; one whose
  capture is taken away, or still down when the page loses focus or is
  hidden, is cancelled. The canvas selects nothing and shows no callout under
  a held finger. `primaryPointerIsTouch()` (`Window/Display.h`) is
  `matchMedia('(pointer: coarse)')`: a phone's or tablet's browser, not a
  desktop's, touch screen or not. The safe area is the page's
  `env(safe-area-inset-*)` (non-zero under `viewport-fit=cover` on a phone
  with a notch or a home indicator), read through a hidden probe on every
  resize and clipped to where the canvas meets those edges. Focus and blur are
  the window's activation, and a blur forgets the keys held.
- **Keys** (`Graphics/Keyboard-Web.{h,cpp}`). `KeyboardEvent.code`, the
  physical key named for its place on a US layout, maps to `KeyCode` through
  one table both ways; `KeyboardEvent.key` is the text when it is one
  character, and Enter, Tab, Backspace, Escape and Delete type the control
  characters the other platforms give them. `isRepeat` is the browser's own
  repeat. `charactersIgnoringModifiers` and `keyCodeToCharacter` are what the
  key last typed with nothing held — the only way a page learns its layout —
  falling back to the US letter or digit. The polled `Keyboard` state is what
  the key events left behind, and `Window::isKeyPressed`'s native unit is the
  `KeyCode` itself, as on Android. Meta is `command`. Ctrl/Cmd+V alone is
  held back for its paste event (see "Clipboard").
- **Gamepads** (`Input/GameInput-Web.cpp`, the mapping in
  `Input/WebGamepad-Web.{h,cpp}`). The Gamepad API through Emscripten's
  `html5.h`, which is poll-only: a `GameInput`'s backend samples
  `navigator.getGamepads()` on every animation frame, on the one thread, and
  pushes each pad's whole state while the window is key, the queue keeping
  only the changes; regaining focus polls at once. Keys and mouse stay the
  window's, so `backendName()` says "Window events". A browser lists a pad
  only once it has been pressed since the page loaded, so that press is when
  it connects; a pad gone from its index, or a different `Gamepad.id` there,
  disconnects it, and a new id is never reused. The W3C standard layout maps
  by position: buttons 0-3 the faces, 4/5 the shoulders, 6/7 the triggers
  (their analog `value`, 1 when only `pressed`), 8 `Back`, 9 `Start`, 10/11
  the stick clicks, 12-15 the d-pad, 16 `Home`; axes 0-3 the sticks, y
  flipped up, raw with no deadzone; a DualSense's touchpad click (17) and
  anything past it are dropped. A pad whose `mapping` is not `"standard"` is
  ignored, as if absent, as Linux ignores joystick-class devices: its raw
  order says nothing about which control is which. The family comes from the vendor
  id in `Gamepad.id` (Chrome's `Vendor: 054c`, Firefox's `54c-ce6-` prefix),
  else from its name; the player index is -1. Where there is no
  `navigator.getGamepads` — under node — there is no backend. No rumble.
- **File drops.** The canvas's `dragenter`, `dragover`, `dragleave` and
  `drop` for a drag carrying files go to the view under the pointer that
  takes file drops, as stand-in names while it hovers and as the dropped
  files' copies in the in-memory file system once dropped (see "Files the
  page hands over").
- **Display** (`Window/Display-Web.cpp`). The frame is the screen's size, the
  work area the viewport (`innerWidth` × `innerHeight`), which is what a canvas
  can cover, and the backing scale `devicePixelRatio`; all read live. A change
  of `devicePixelRatio` — a zoom, a move to another display — is caught by a
  `matchMedia('(resolution: <n>dppx)')` query re-armed each time, and every
  window takes the new scale: its backing size, then its presenting views'
  surfaces, then `backingScaleChanged` down the tree. Under node the display is
  the 1280 × 800 fallback at scale 1. `isSystemDarkMode` is
  `prefers-color-scheme`.
- **Frames** (`Helpers/AnimationFrame-Web.{h,cpp}`). One
  `requestAnimationFrame` per request, or a 60 Hz timeout under node, which has
  none; plain JS like the loop's timers, so it holds no runtime keepalive, and
  every pending one is cancelled when the runtime exits. `DisplayLink`
  (`Helpers/DisplayLink-Web.cpp`) re-requests one each frame and queues its
  tick through `callAsync`, coalescing as the Linux pacing thread does, so it
  stops while the page is hidden.

The listeners, the observers, the scale query and the frames are all released
when the runtime exits (`addOnExit`), so a quit with a window up calls nothing
into the exited runtime.

### The surface a presenter gets

Every presenting view (`requestViewSurface`, `View/View-Linux.h`) gets a
`<canvas>` of its own at its bounds, as a Wayland subsurface is on desktop
Linux (`View/WebViewSurface-Web.cpp`, the DOM half `eacp_web_view_canvas_*` in
`Window/Window-Web.js`), so a window holds as many as it has presenting views:
a sidebar, a toolbar and a content view each draw in their own rectangle. The
view canvas, `eacp-canvas-<window id>-view-<n>`, is a sibling of the window's,
inserted after it and after every view canvas the window already has, so a new
one starts on top; `position: absolute` in the containing block the two share
(an owned canvas's `<div>`, a page canvas's positioned ancestor), its left and
top the window canvas's `offsetLeft + clientLeft` (and `offsetTop +
clientTop`) plus the view's origin in the window (`linuxViewOriginInWindow`),
and its CSS size the view's size in points. It copies the window canvas's
`z-index` when that is not `auto`, and has `pointer-events: none`, so the
window's canvas still receives every pointer, wheel and key event and the
input path is the one above. `placeAbove` moves it in the document to just
after its sibling, which is how the shared layer restacks. The offsets are
re-applied when the window canvas resizes (its `ResizeObserver`) and when the
page does, and while a window has view canvases one `requestAnimationFrame`
loop checks the window canvas's offset each frame, so the views follow it when
the page's layout moves it without resizing it. The window's own canvas
stays, drawn by nothing, under them. The record's `NativeSurfaceHandle` is:

- `kind` — `NativeSurfaceHandle::Kind::Web`;
- `surface` — a `const char*`, the view canvas's CSS selector
  (`"#eacp-canvas-1-view-1"`), NUL-terminated, owned by the view's surface and
  valid until the record's `onLost`. It is what
  `WGPUEmscriptenSurfaceSourceCanvasHTMLSelector` takes;
- `window` — the window's id, never zero;
- `connection` — null.

`pixelWidth`/`pixelHeight` are the view canvas's `width`/`height` attributes,
the view's bounds times `devicePixelRatio`, rounded, at least 1 (written only
when they change, since writing them clears the canvas), so a presenter
configures its context at that size and reads `onResized` for a change (a
resize of the view, a scale change); it never sets the canvas's size itself.
A `GPUView` with a render scale below one configures its context, and so the
canvas, smaller; the browser stretches it over the CSS size, and a move
leaves that size alone. A
move of the view or any of its parents moves the canvas without an
`onResized`. `scale` is `devicePixelRatio`. `requestFrameCallback` is one
`requestAnimationFrame`, and `onFrameDone` runs inside it rather than on a
later turn, which is where a canvas is best drawn. `onAvailable` comes a turn
after the request, once the window is shown and the view has a non-empty size;
`onLost` — and the canvas removed — when the window is hidden or destroyed, or
the view leaves it, hides or shrinks to nothing. Under node there is no canvas,
so `onAvailable` never fires.

## The GPU

`EACP_HAS_GPU` is on: `eacp-gpu` is a WebGPU backend over Emscripten's
`emdawnwebgpu` port, whose `--use-port=emdawnwebgpu` reaches every link that
takes `eacp-gpu`, and its shaders are WGSL, which `eacp-gpu-codegen` emits
itself (`ShaderBuilder` picks `ShaderBackend::WebGPU` on the web).
`Lib/eacp/GPU/README.md`, "The web", is the account; what a web app sees:

- **A device before `main()`.** A browser hands out the adapter and the device
  asynchronously, and `GPU::Device` is not, so `CMake/Web/WebGPU.js`, a
  `--pre-js` on every executable linking `eacp-gpu`, holds `main()` back with a
  run dependency until the device is there (or has failed to come), with every
  feature and the highest limits the adapter offers. Under node, or in a page
  with no `navigator.gpu`, there is none, `Device::isValid()` is false, and
  every GPU test and example stands down as on a machine with no GPU.
- **Reading back needs the nested pump.** `Buffer::read`, `Texture::read`,
  `CommandBuffer::wait`/`commit`, a shader's compile messages and a
  pipeline's validation wait for a callback, which an executable linked with
  `eacp-core-nested-pump` does by suspending through JSPI, and only on
  `main()`'s stack. Without it, and with it in an animation frame, a DOM
  handler or a canvas frame (below), `Device::supportsReadback()` is false (it
  answers for where it is called, not for the executable), the reads leave
  their destination as
  it was (with a message, once), `GPUView::renderNativeContent` returns an
  empty image, the waits return at once, and a texture or pipeline counts as
  valid until the device answers on a later turn - then a refused one turns
  invalid and is logged; `commitAsync`, `Buffer::update` at any offset and
  everything drawn still work. So a GPU
  example that reads results back in `main()` is a `NESTED_PUMP` one
  (`Compute`, `AsyncCompute`, `CpuCompute`, `PathBench`), and one that only
  draws is not.
- **A `GPUView` is a canvas.** It configures a WebGPU context on the
  view canvas the window hands over ("The surface a presenter gets") in
  `bgra8unorm`, renders each frame into the context's current texture, and the
  page shows it when the turn returns; continuous rendering is paced by
  `requestAnimationFrame`. Nothing waits while such a frame is open
  (`WebGPUCanvasFrameScope`, from the texture to the submit), even on
  `main()`'s stack in a `NESTED_PUMP` executable: a suspension there ends the
  turn, the page presents and expires the texture, and the frame's submit
  fails with "Destroyed texture used in a submit" while the animation frame
  that arrived meanwhile is dropped, stalling continuous rendering. So a
  pipeline, texture or shader library made inside `render` (a lazy first-frame
  build, a `GPUComponent::targetChanged`) is made without waiting for its
  validation, as in an app without the pump, and a read-back there is
  skipped. `PresentTests-Web.cpp` (`GPUTests`, `WebPresent/`) is the case.
- **Errors are printed.** A validation error the device reports, and a lost
  device, are printed on stderr as `WebGPU: ...`, which the ctest entries of
  an app linking `eacp-gpu` fail on.
- **Hand-written shaders are WGSL.** `ShaderSource::native(ShaderDialects)`
  takes a shader's MSL, HLSL, GLSL and WGSL and keeps the one the platform's
  backend compiles, so an example such as `Triangle` carries all four and no
  web branch.
- **Where Chrome on Metal strays from WGSL, the codegen does not call the
  built-in.** Chrome lowers WGSL to MSL there, and a few built-ins come out
  as Metal computes them rather than as WGSL defines them: `asinh` cancels for
  a negative argument, the normalized packs round differently, and a signed
  `extractBits` whose clamped count is 0 gives -1 for a negative value where
  WGSL says 0. Each is a helper in the emitted WGSL instead
  (`ShaderWgslHelpers.cpp`; for `extractBits` only on `i32` and its vectors,
  as `extractBits_int`, `extractBits_int2`, ...), so `WgslIntrinsics` and the
  other GPU groups match their CPU twins on Metal.

Headless Chrome on macOS exposes WebGPU (Metal) only with its GPU process:
`Launch.mjs headless --webgpu` drops the `--disable-gpu` every other run gets
and adds `--enable-unsafe-webgpu`, which Linux needs and macOS ignores. On
Linux it also adds `--enable-features=Vulkan`, since Chrome's WebGPU runs on
Vulkan there and leaves it off; without it `requestAdapter` never answered on
the Linux machine it was tried on. Linux runs are then SwiftShader's
throughout: `--use-webgpu-adapter=swiftshader` gives the page Chrome's own
adapter (`google swiftshader`), `--use-angle=swiftshader` puts the
compositor's GL on ANGLE over the same, and `--use-vulkan=swiftshader` puts
Chrome's own Vulkan, which backs a WebGPU canvas's texture, on the SwiftShader
Chrome ships rather than the system's Vulkan loader. A machine with no GPU (a
CI runner) has no Vulkan driver for that loader (`vkCreateInstance() failed:
-9`), and without the last two flags it has no shared image for the canvas's
texture: the GPU process drops the page's instance on the first frame a canvas
presents, and the device is lost ("Instance dropped in popErrorScope").

## Text

`EACP_HAS_TEXT` is on: the glyph rasterizer is desktop Linux's,
`Text/GlyphRasterizer-Linux.cpp` unchanged, over Emscripten's FreeType
(2.14) and HarfBuzz (3.2) ports, whose `--use-port=freetype` and
`--use-port=harfbuzz` reach every link that takes `eacp-text`. What differs is
where faces come from. The rasterizer asks a font discovery
(`Text/FontDiscovery-Linux.h`) to resolve a family and to list the faces a
missing codepoint may fall back to; on Linux that is fontconfig
(`FontDiscovery-Linux.cpp`), and on the web a registry of the fonts the
program carries (`FontDiscovery-Web.cpp`):

- **Bundled fonts.** `ThirdParty/DejaVu` holds DejaVu Sans and DejaVu Sans
  Mono 2.37, regular and bold, beside their license. While
  `EACP_WEB_DEFAULT_FONTS` is on (the default) `eacp-text` embeds them through
  ResEmbed, so every web app that links it carries them in its wasm and
  registers them, read in place with no copy, the first time a rasterizer is
  made. They are the defaults: `Text::defaultMonospaceFamily()` is `DejaVu
  Sans Mono` and `UI::defaultUIFontFamily()` `DejaVu Sans`, as on Linux. An app
  that brings its own fonts turns the option off and saves their bytes (below).
- **Resolution.** A family registered under that name or PostScript name is
  itself; `monospace`, `ui-monospace` and the stock fixed-pitch names of the
  other platforms (`Menlo`, `Monaco`, `Consolas`, `Courier`, `Courier New`,
  `SF Mono`, `Liberation Mono`) resolve to DejaVu Sans Mono, and every other
  name to DejaVu Sans, so a request is never left with nothing, as fontconfig
  never leaves one, and `resolvedFamily()` names the substitute. With the
  bundle off and nothing registered no family resolves.
- **Fallback.** A codepoint the face lacks is looked for in every other
  registered family, bundled ones first, in the face nearest the variant, a
  colour face first for one that wants emoji presentation.
- **Registering more.** `Text::registerMemoryFont(bytes, size)` works as on
  every platform: the bytes are copied and the face joins the registry under
  its own family and PostScript names, as a family of its own and as a
  fallback for the others. An app can embed a file with `res_embed_add` and
  register it (as `Apps/GPU/VariableFont` does), or register bytes it
  fetched. A variable face's axes work as on Linux.
- **Emoji.** No colour emoji font is bundled (Noto Color Emoji alone is about
  10 MB). An emoji DejaVu Sans covers — most of the Emoticons block and the
  symbols and dingbats — falls back to it and draws as a monochrome mask in
  the text's colour; one it does not is the missing-glyph box. An app that
  registers a colour font gets colour: FreeType draws CBDT/sbix and COLRv0
  bitmaps, and the port's HarfBuzz is too old for `harfbuzz-raster`, so a
  COLRv1-only face draws as its monochrome outline.
- **Bidi and scripts.** The UAX #9 pass in `Text/Bidi` runs before itemizing,
  as on Linux, so mixed Hebrew, Arabic and Latin shape in visual order; DejaVu
  Sans covers Latin, Greek, Cyrillic, Hebrew and Arabic. There is no CJK face:
  Han and kana draw as the missing-glyph box unless the app registers one.
- **Synthesis.** Italic is the synthetic oblique (no oblique face is
  bundled), and a weight above the bold face's or between regular and bold
  takes the nearest face by CSS's rules. HarfBuzz 3.2 has no synthetic bold or
  slant of its own, so a synthesized bold is drawn wider than it is measured,
  as on a Linux with an old HarfBuzz.

The cost is in every app that links `eacp-text`. Measured on Release builds
with `EACP_WEB_SINGLE_FILE` off, before the examples moved into the gallery
(so each demo below was an executable of its own): the four fonts are 2,135,464 bytes of the
wasm, 1.13 MB gzipped and 0.75 MB with brotli (`GlyphAtlas.wasm` is 4.54 MB
with them and 2.40 MB with `-DEACP_WEB_DEFAULT_FONTS=OFF`; `WidgetGallery.wasm`
4.93 MB and 2.80 MB), and the text stack itself — FreeType, HarfBuzz,
`eacp-text` and the sprite batcher — is most of the 1.83 MB (0.66 MB gzipped)
between `GlyphAtlas.wasm` without fonts and `Triangle.wasm`, which draws no
glyphs (0.57 MB). A single-file build embeds that wasm in its `.js`, about an
eighth larger.

The menu bar `setApplicationMenuBar` draws in the window on Linux is not drawn
on the web yet: `eacp-ui`'s presenter is Linux's alone.

## Alerts

`Apps::showAlert` is a `<dialog>` element the page shows with `showModal()`
(`Core/App/Alert-Web.cpp`), not `window.alert` or `window.confirm`: those
block the browser's main thread, which is the loop's one thread, so nothing
draws or answers while they are up, and they offer one or two fixed buttons.
The dialog keeps the API's shape instead — asynchronous, any number of
labelled buttons, the answer on the main thread — and the browser makes the
rest of the page inert and moves the keys off the canvas while it is up. The
title, message, an icon badge per `AlertIcon` and the buttons (the first on
the right) are styled inline from one `<style>` the first alert adds, in the
page's light or dark scheme. The default button has the focus, so Return
presses it; Escape answers the cancel button and does nothing without one.
Chrome lets a page refuse Escape only once without a click in between, so a
second Escape closes the dialog anyway, and a dialog closed without a button
answers unanswered (the cancel button, else the default). Open dialogs are
removed when the app shuts down. Under node there is no document, so an alert
is logged and answered unanswered, as headless is; `Apps/UI/AlertDemo` is the
hand check in a page.

## Files

An app's file system is Emscripten's in-memory one, and an app run under node
through `Launch.mjs node` gets the same in-memory file system, not the host's.
`FilePath`'s roots come from `FilePath-Linux.cpp`, reused, over Emscripten's
default environment (`HOME` is `/home/web_user`), so `appSupportDirectory()`,
`appCacheDirectory()` and `tempDirectory()` resolve to paths inside that file
system; `tempDirectory()` drops a trailing separator from `TMPDIR`, which a
build under node inherits from macOS. The test suites, linked with
`-sNODERAWFS=1`, see node's real file system and the host's environment
instead.

In a page the app data directory, `appDataDirectory()` (`$XDG_DATA_HOME`, else
`$HOME/.local/share`), and so every `appSupportDirectory()` under it, survives
a reload: `CMake/Web/PersistentStorage.js`, a `--pre-js` that
`eacp_web_link_options` gives every executable not linked `NODE_FILESYSTEM`
(with `-lidbfs.js` and `-sFORCE_FILESYSTEM=1`), mounts Emscripten's IDBFS
there in a `preRun`, after the page's own, so a page that sets `HOME` or
`XDG_DATA_HOME` in `ENV` from its `preRun` moves the mount with it. It then
holds `main()` back with a run dependency, as `WebGPU.js` does for the device,
until what the origin's IndexedDB holds for the directory has been read in, so
the app reads its saved files from its first line as on any other platform.
From then on IDBFS's `autoPersist` writes back a file once it is closed, and a
rename, an unlink and a directory made or removed as they happen, a turn
later, batched; a rename is how `Files::writeFileAtomically` and Miro's saves
land, and is covered. The page being hidden (`visibilitychange`) or left
(`pagehide`) writes everything back at once as well. IDBFS's own exit hook
closes its database even under a write still in flight, which failed a file
saved just before `Apps::quit()`; the pre-js defers that close until the last
write has finished. IDBFS's write-back also listed the files in memory before
waiting for the database's list, so a file renamed or removed in between (a
download's partial file put in place) was missing when written out, and the
error raised for it called into a program that might have exited, an abort
in a Debug build (`OnlineResourceDemoHeadless` on CI); the pre-js reads the
database first and lists and writes the files in one turn. Nothing is
written in place: a write goes to memory first,
so a page killed within a turn of it can lose that write. The database is the
origin's and is named after the directory, so every app on one origin shares
it, as apps share one home folder: two tabs writing at once each write back
their own view of it, and the last one wins. The cache and temporary
directories stay in memory. Under node, which has no IndexedDB, nothing is
mounted, nor where a page sets `Module.eacpPersistentStorage = false`.
`PersistentStorageHarness` (below) is the case.

`Files::executablePath()` is the program's `.js` (`Utils/Files-Web.cpp`):
node's absolute path for it, or in a page the path of its URL, the nearest a
page comes to an executable's path. `resourcesDirectory()` is its directory.
`MemoryMappedFile` is the POSIX one, and Emscripten maps by copying into
memory, so a view larger than wasm32's address space cannot exist.

### Files the page hands over

A browser gives a page the user's files as `File` objects, data with a name
and no path. So picked and dropped files are read (`File.arrayBuffer()`) and
written into the file system before the app hears of them, and it gets
paths, as on every other platform: `App/FilePicker-Web.{cpp,js}` (the
`EacpWebFiles` store, which `Window/Window-Web.js` shares for drops).

- **Where they land.** Each pick or drop gets a fresh folder,
  `tempDirectory()/eacp-picked-files/<n>` or
  `tempDirectory()/eacp-file-drops/<n>` (`/tmp/...` in a page), and each file
  keeps its own name there, with " 2", " 3"... before the extension when two
  in one drop share a name. A file the browser cannot read (a folder dragged
  in) is left out.
- **Their lifetime.** The temporary directory is in memory, not IndexedDB, so
  the copies last until the page is closed or reloaded, or the app removes
  them; each costs its size in the page's memory meanwhile, so an app that
  keeps a file moves it into `appSupportDirectory()` (which persists, above)
  and one that is done with it deletes it. A file is read whole before it is
  written: a very large one can run the page out of memory.
- **Picking** (`chooseFileAsync`, `chooseFilesAsync`, and so
  `chooseMediaAsync`) is a hidden `<input type=file>`: `allowedExtensions` are
  its `accept` list, `allowMultiple` its `multiple`, and since `accept` is
  only a hint some choosers let the user override, a picked file with none of
  the extensions is left out too. The input is opened with `showPicker()`
  (`click()` where there is none), which a browser allows only inside a user
  gesture: called from a click or a key handler, as eacp's events are
  delivered from inside the browser's own, it opens; called otherwise it is
  refused, a console warning says so, and `onChosen` gets nothing. The answer
  comes on the main thread, exactly once, after the files are stored; a
  cancelled chooser answers nothing through the input's `cancel` event, which
  a browser older than Chrome 113, Firefox 91 or Safari 16.4 does not fire,
  so there a cancel is never answered. `title` and `initialDirectory` mean
  nothing to a browser. The blocking choosers, and the save and folder
  choosers, answer `nullopt` or nothing (see "What is stubbed").
- **Dropping** onto a window's canvas reaches the deepest visible view under
  the pointer that called `setAcceptsFileDrops()`, as on Windows, so a
  `ComponentHost` and its `FileDropTarget`s work unchanged. While a drag
  hovers a browser names none of its files, only each item's MIME type, so
  `fileDragEnter` and `fileDragMove` get stand-ins, one per item: "Dropped
  File" with the extension the type stands for (`image/png` is `.png`,
  `model/gltf-binary` `.glb`; none for a type the page does not know, or an
  empty one), in the folder the drop will be stored in. The view's answer
  sets the drag's `dropEffect`, `copy` or `none`, except that a refusal is
  not trusted when an item's type said nothing (a `.gltf` or `.glb` usually
  has none), and the drop goes ahead for the real names to decide. On the
  drop `filesDropped` gets the stored files, a turn or more later, at the
  point dropped, the view under it found again then; the drag is not exited
  first, and a drop none of whose files could be stored is an exit instead.
  The default of every file drag over the canvas is prevented, so a file let
  go over it never makes the browser open the file in place of the app.
  `startFileDrag` still returns false: no drag out of a page.

## Clipboard

A page reaches the system clipboard only asynchronously
(`navigator.clipboard`, behind a permission and a focused page) or inside the
user's own copy, cut and paste events, while `Clipboard` is synchronous. So
`App/Clipboard-Web.cpp` keeps a mirror of the clipboard's text that reads
answer from, and `App/Clipboard-Web.js`, a JS library `eacp-core` adds to
every link, keeps it current on the browser's main thread:

- **`copyText`** sets the mirror and returns true, then writes the system
  clipboard: through a `copy` event of its own (`execCommand('copy')`, its
  data set in a capturing listener), which works synchronously on any origin
  inside a user gesture, as a copy made from a key or a click is, and
  otherwise through `navigator.clipboard.writeText`, fire and forget, its
  refusal ignored. A copy from a worker of a `THREADS` app writes the mirror
  at once and the page a turn later, through `callAsync`.
- **`getText` and `hasText`** read the mirror, so they answer at once and
  never prompt. Unlike the other platforms' reads, they do not see a copy
  made in another application until the page hears of it.
- **The mirror follows the page**: every `paste` event on the document sets
  it to the event's plain text (empty when it carries none, an image say), a
  `copy` or `cut` elsewhere on the page to what was copied, and the page
  coming back into focus or view to `navigator.clipboard.readText()`, only
  where `navigator.permissions` already says `clipboard-read` is granted
  (Chrome, once the user allowed it): asking would prompt on every focus, and
  Firefox and Safari pop up a paste button for each read. A read started
  before a later `copyText` is dropped.
- **Pasting into a view.** Ctrl/Cmd+V on a window's canvas (`Window-Web.js`)
  is not delivered on its `keydown`, nor its default prevented: the browser's
  default for it is the `paste` event, which fires on the document within
  the same task, fills the mirror, has its default prevented, and only then
  hands the key on, so a `TextEditor`'s paste finds the text the user
  pasted. A browser that fires no paste event gets the key a task later
  (`setTimeout`), with the mirror as it was. The polled key state of that
  key lags with it.
- **`copyFiles`** returns false: a page's clipboard holds no file paths.
- Under node, and on a worker, there is no document: the mirror is the whole
  clipboard, so `CoreTests`' clipboard cases run against it there.

Only text: images and other kinds of a paste are not read, and
`navigator.clipboard.read()` is not used. Only Chrome has run it, headless
(`WebWindowHarness`), through synthetic events, which carry no user
activation: a real copy to the system clipboard and a trusted paste are
untried in any browser.

## WebAssembly jobs

A page starts no processes, but it can run another WebAssembly module in a web
worker, away from its own thread. `Processes::WasmJob`
(`Core/Process/WasmJob.h`) does so, like a process with arguments, an
environment, stdin and files, whose events arrive on the main thread:

```cpp
auto options = Processes::WasmJobOptions {};
options.arguments = {"--verbose", "in.txt"};
options.inputFiles = {{"in.txt", contents}};
options.outputPaths = {"out.txt"};
options.onOutput = [](std::string_view text) { show(text); };
options.onFinished = [](const Processes::WasmJobResult& result) { use(result); };

job.emplace(program, std::move(options)); // a std::optional<WasmJob> member
```

- **`WasmModule`** compiles its bytes once, in the background; every job made
  from it, or from a copy of it, shares the compiled code. Bytes that are no
  module make each of its jobs crash with the engine's message.
- **`onFinished`** is called once, always on a later turn: `exited` with a code
  and the output files, `crashed` with a message (a trap, or a worker that
  could not start), or `terminated`. Nothing waits for a job, so it needs no
  nested pump.
- **`terminate()`** ends the worker at once, an endless loop included, and no
  output follows it. Destroying the `WasmJob` does the same and calls nothing.
- **No headers needed.** A job shares no memory with the page, so it needs no
  cross-origin isolation, and works in `THREADS` apps too, from their main
  thread only. The worker's script is in the app's `.js` and starts from a
  Blob URL, so `EACP_WEB_SINGLE_FILE` makes no difference; a page with a
  Content-Security-Policy has to allow `worker-src blob:` and
  `'wasm-unsafe-eval'`. Under node a job is a `worker_threads` worker.

Off the web `canRunWasmJobs()` is false, and every job reports a crash.

By default a module is a WASI preview 1 program, what clang makes for
`wasm32-wasip1`: it has a `_start`. `Process/WasmJobWorker-Web.js` serves it
arguments, environment, standard streams, clocks, random numbers and a file
system in memory. That one starts with the input files and their folders, `/`
being both its root and the working directory, and ends with the job; a folder
for an output has to be made by the program or come with an input file. There
are no links, sleeping, sockets or threads, whose calls fail with `ENOSYS`,
and stdin is all there from the start. `stackOverflowed` tells of the engine's
call stack. A program can also run out of the stack in its own memory, which
is an ordinary crash, usually `memory access out of bounds`.

`workerScript` replaces the WASI part for a module of another kind, such as
one with Emscripten's own JavaScript. It is the source of a classic script,
which calls `serveWasmJob` once with a function that runs the job:

```js
serveWasmJob(async ({module, args, environment, stdin, files, outputs, baseUrl,
                     write}) => {
  importScripts(new URL('Tool.js', baseUrl));
  write('stdout', 'text or a Uint8Array');
  return {exitCode: 0, files: new Map([['out.txt', bytes]])};
});
```

`module` is the compiled `WebAssembly.Module`, `args` starts with the
program's name, `environment` is a list of `NAME=value`, `stdin` a
`Uint8Array`, `files` a `Map` from path to `Uint8Array` as the returned one
is, and `outputs` a list of paths. `baseUrl` is the page's URL, since relative
ones do not resolve in a Blob's worker (empty under node, which has no
`importScripts` either). A page opened from `file://` runs jobs, but Chrome
lets none of their workers import a file: there, `workerScript` has to hold
everything it needs. What the function throws is reported as a crash.

## What is stubbed

Each of these answers the way the other platforms without the feature do, so
callers need no special case:

- **Processes**: `Process-Default.cpp`, the source iOS shares, launches
  nothing; `launched()` is false and `run()` returns a result whose `launched`
  is false. What can run instead is a WebAssembly module (see "WebAssembly
  jobs").
- **Dynamic libraries and hot reload**: `DynamicLibrary` is always invalid,
  with "dynamic libraries cannot be loaded on the web" as its reason.
  `eacp_add_plugin` stops the configure with a `FATAL_ERROR`, since the web
  loads no dynamic libraries, so a web build has no plugins.
  `eacp_add_hot_reload` is always static there, and the hot-reload sources
  stay in the web `eacp-core`.
- **Role**: one wasm module with no dynamic linking, so the copy is always the
  application and the only image (`ModuleInfo-Web.cpp`); `EACP_CLAIM_COPY`
  finds nothing to claim.
- **File pickers**: the blocking ones, which a page cannot be, return
  `nullopt` or nothing, and so do the save and folder choosers, async or not
  (the async file choosers pick, see "Files the page hands over");
  `openWithSystem` and `revealInFileManager` return false.
- **`openExternalURL`** opens a new tab in a page and does nothing under node.
- **Launch at login, the Dock, badges, power-off notice, signing** do nothing
  or answer false.

## Testing

`Tests/` builds `CoreTests`, `NetworkTests`, `GPUCodegenTests`,
`CpuComputeTests`, `MLGraphTests`, `ScriptHostTests`, `GraphicsTests`,
`GPUWidgetsTests`, `UITests` and `SVGTests` (the device cases of
`GPUWidgetsTests` and `UITests` stand down there) for
the web, each
linked with `eacp-core-nested-pump` and `-sNODERAWFS=1`, and runs them under
node; `UITests` leaves out `ExitTests`, whose harness is a child process.
`TextTests` and `SVGImageTests` draw through the GPU, so they run in headless
Chrome as `GPUTests` does (below). The node-only link options are given per target, to the suites and
`CpuComputeBench`, not to the whole `Tests/` directory, so an executable there
that must also run in a page is not made node-only. What a platform without threads, processes or modules cannot run is left
out of the source lists or self-skips: `ThreadTests`, `ThreadPoolTests` and
`MutexTests` give way to `ThreadlessTests-Web.cpp`, which checks the refusing `Thread`, the
zero-thread pool, its inline waits, a running task counting as a pool thread,
groups destroyed from their own task or callback, and `runAsync` without a
thread; `ConsoleTests`, `BuildRunnerTests`, `DynamicLibraryTests`,
`ReloadableLibraryTests`, `HotReloadLoopTests`, `ReloadableTests` and the
modules they load, the module-role and module-info harnesses and the whole
`ProcessTests` binary are not built; the cases that drive a second thread, and
the FIFO and 2 GiB mapping cases, return early. In `NetworkTests` every case
that starts a server of its own is behind `EACP_HAS_SOCKETS`, so the web build
has the pure
cases and three web suites instead (`HttpWebTests-Web.cpp`,
`OnlineResourceWebTests-Web.cpp`, `WebSocketWebTests-Web.cpp`), which talk to
`Tests/Network/Web/TestServer.mjs`, a node server on two loopback ports (so a
redirect can cross origins) that sends CORS headers unless asked not to. ctest
starts it as a fixture (`WebTestServerStart`/`WebTestServerStop`) for the
groups that need it, and the cases read its addresses from the state file it
writes. `GraphicsTests` runs headless, as its `TestMain` asks on every
platform, so under node it is the suite desktop Linux's first CI lane runs:
the portable cases, the image codec over stb, the shared pointer trackers
(`PointerTrackerTests.cpp`, Linux's too) and the web's key table, key text and
polled key state (`KeyCodeTests-Web.cpp`), and the Gamepad API mapping and
feed (`GameInputTests-Web.cpp`, through a stand-in `navigator.getGamepads()`
the test installs, node having none); its cases that start a
thread return early. The canvas itself is `WebWindowHarness`'s, below.

NanoTest registers a cross-compiled suite as one entry, since it cannot run it
at build time. `eacp_web_discover_tests` (`CMake/Web.cmake`,
`CMake/Web/DiscoverTests.cmake`) does instead: when ctest reads the directory
it runs `<suite>.js --list-tests` through node and registers one entry per
case group, `--test-group <group>`, as `NANO_TEST_GROUP_BY PREFIX` does
natively, and `CTestCustom.cmake` tells ctest to ignore the whole-suite
entries. A suite that cannot be listed — not built, crashed, listed nothing —
is one failing entry, `<suite>.discovery`, carrying the reason, rather than a
quiet zero.

```bash
cmake --build build-web
ctest --test-dir build-web --output-on-failure
cmake --build build-web --target HelloLoop-run
```

Because the suites link JSPI they need a node that has it:
`EACP_WEB_TEST_NODE` (cached, the node and its flags) is the first of the
emulator, `/opt/homebrew/bin/node` and `/usr/local/bin/node` that has
`WebAssembly.Suspending`. Node 25 and later have it, node 24 only behind
`--experimental-wasm-jspi`, which configure does not try, node 22 not at all;
with none found the configure warns, the test node is the emulator, and the
suites fail. Pass `-DEACP_WEB_TEST_NODE=<node>` to name one, and a node 24 as
a list with its flag, `-DEACP_WEB_TEST_NODE="<node>;--experimental-wasm-jspi"`.
An app links no JSPI unless it says `NESTED_PUMP`, so the ctest entries ask
nothing of the emulator's node beyond wasm exceptions, and `<app>-run` uses it
only for the launcher; a `NESTED_PUMP` app's launcher is the test node.

That node tier proves the client logic against a real server — statuses,
bodies, multipart, timeouts, cancellation, size limits, resume, the WebSocket
paths, the loop and the pool — but not a browser: node's `fetch()` applies no
CORS, sends any header and returns a redirect it was told not to follow. Nor
does it take the path a real app takes, since the suites link the nested pump.

The second tier is executables built as an app is, without JSPI, each
registered by `eacp_web_add_app_tests(<target>)` (`CMake/Web.cmake`) as two
ctest entries: `<target>`, `Launch.mjs node` under the emulator's plain node,
and `<target>Headless`, `Launch.mjs headless` in the Chrome configure found
into `EACP_WEB_CHROME` (Chrome or Chromium by their usual names and install
paths, Windows' Program Files and LocalAppData included), registered only
where it found one,
with a `STATUS` line saying so where it did not. An entry fails on the exit
code, on not exiting within 60 s, and on what the runtime prints when its exit
is aborted or something calls into it after it exited (`Aborted`, `aborted:`,
`Assertion failed`, `exitRuntime`, `after runtime exit`). Those messages come
from Emscripten's `ASSERTIONS`, which a Debug build has; a Release web build
prints none of them, so there the entries check little beyond the exit code
and the timeout. The node entries are the point: the path real apps take
is tested on a machine without Chrome.

The headless entries share one Chrome per ctest run rather than each start
its own, which cost over a second an entry. `eacp_web_shared_chrome` adds a
ctest fixture of two entries, `EacpWebChromeStart` and `EacpWebChromeStop`
(`EacpWebChromeWebGPU…` for the entries that run with `--webgpu`), which
every headless entry requires, so `ctest -R <name>Headless` brings it along.
`Launch.mjs start-chrome` leaves a headless Chrome listening on a DevTools
port and writes where to `EacpWebChrome[WebGPU]-<ctest pid>.json` in the
build directory, its log beside it; an entry's `--shared-chrome <state.json>`
then opens its page in the Chrome of the `ctest` that runs it (its parent process: two `ctest` runs in one build
directory never share, or stop, each other's), in a browser context of its
own (`Target.createBrowserContext`, its own storage and cache, gone when the
entry ends or is killed), on its own server's port, in a window of its own
that is never throttled for being in the background. With no state file,
or no Chrome answering at it (`ctest` run from a subdirectory without the
fixture, or the command run by hand), the entry starts a Chrome of its own as
before, saying so when a state file named a Chrome it could not reach. Should
the shared Chrome go away while an entry's app runs, the entry says so,
prints the shared log, and runs the app again, once, in a Chrome of its own.
`EacpWebChromeStop` leaves the run's log as `EacpWebChrome[WebGPU].log`, and
`EacpWebChromeStart` stops the Chromes of runs killed before their stop
entry. The shared Chrome runs without the GPU watchdog and without a limit
on GPU process restarts: on a loaded machine the watchdog kills a GPU process
that is only slow, and past the limit Chrome exits, either losing every
page at once. A failed entry prints only the part of the shared log written
while it ran, which at `-j` holds the other pages' lines too. Chrome's verbose GPU, Dawn
and WebGPU logging is off unless `EACP_WEB_CHROME_VERBOSE=1` is set in the
environment. An entry ends 100 ms after the app exits, so whatever calls
into the exited runtime soon after is still caught.

Most of what is left of an entry's time, past its `--run-for`, is loading
the Gallery, and in a Debug build most of the Gallery is DWARF: 108 MB of
`Gallery.js` against 29 MB linked with function names alone. The web CI
lane configures `-DEACP_WEB_DWARF=OFF` for that (`Docs/Build.md`, "Web"),
which keeps `ASSERTIONS` and the named stack traces; on the `linux` box a
plain entry went from about 3 s to about 1.5 s run alone. A separate
`.wasm` (`EACP_WEB_SINGLE_FILE` off) measured no faster: each entry's
browser context has a cache of its own, so Chrome's wasm code cache is
never reused across entries.

`Tests/CMakeLists.txt` registers these first:

- `HelloLoop` runs `callAsync`, `callAfter` and a `Timer` on the page's loop
  in order and quits.
- `HelloNetwork` talks to a test server of its own (its `COMPANION`). It
  checks that a blocking call is refused in an app, then runs GET, POST, a
  404, a timeout, followed and unfollowed redirects, a download read back,
  `fetchAsync` twice and a WebSocket echo and close, each started from the
  last one's callback, and prints what the browser did where browsers differ
  from node.
- `QuitWithTimerHarness` (`Tests/Core/QuitWithTimerHarness-Web.cpp`) quits
  with a static `Threads::Timer` alive, whose teardown during static
  destruction must not abort the exit.
- `QuitWithTimedFrameHarness` (`Tests/GPU/QuitWithTimedFrameHarness-Web.cpp`)
  submits a timed frame in the turn that exits, so its timestamp readback is
  pending during static destruction and answered after the exit; neither may
  abort. Under node, with no WebGPU device, it only quits.
- `NoPumpWaitHarness` (`Tests/Core/NoPumpWaitHarness-Web.cpp`) checks the
  refused waits of "The nested pump" from `main()`, from a `callAsync`
  callback and from a `setTimeout` handler: `Async::waitFor` throws
  `AsyncError` (and returns a value a queued callback resolves),
  `runEventLoopUntil` returns false at once without throwing (and true when a
  queued callback satisfies it), and a direct `runEventLoopFor` with a
  positive timeout throws `std::logic_error`.
- `PersistentStorageHarness` (`Tests/Core/PersistentStorageHarness-Web.cpp`)
  checks "Files" across a reload. In a page it finds the app data directory
  mounted on IndexedDB, writes one file into `appSupportDirectory()` in place
  and one through `writeFileAtomically`, waits until both are in the
  database, and reloads its own page (a `sessionStorage` flag marks the
  second run), which must read both back as written. It then holds the
  database with a transaction of its own, writes a file, and once a
  write-back has started removes it and quits, so the write-back goes on
  after the exit and must not call into the program. Under node, with no
  IndexedDB, nothing may be mounted.
- `QuitWithFetchHarness` (`Tests/Network/QuitWithFetchHarness-Web.cpp`)
  starts an `asyncRequest` the server answers only after 10 s and opens a
  `WebSocket::Connection`; once the socket opens it sends a message, releases
  the connection so the socket stays open across the exit, and quits. Its
  server is a `COMPANION` `TestServer.mjs`, as `HelloNetwork`'s is, not the
  ctest fixture, and nothing may call into the exited runtime.
- `Console` (`Apps/Console/Console`), the desktop example unchanged: a 1 Hz
  `Timer` that logs four ticks and quits.
- `ZipDemo` (`Apps/Console/Zip`), unchanged: an archive built in memory,
  written to the in-memory file system, read back, extracted and deflated, in
  `main()` with no loop.
- `WebWindowHarness` (`Tests/Graphics/WebWindowHarness-Web.cpp`) opens a
  window with a recording view and two presenting children. In a page it checks
  the canvas (shown, its CSS and backing sizes at `devicePixelRatio`), then
  dispatches DOM events on it — a move, two quick presses counting 2, a drag
  and its delta, a right press, a pixel and a line wheel, a key kept (its
  default prevented, the polled state holding it) and released (passed on),
  Ctrl+V held back until a paste event fills the clipboard and then let in
  with the pasted text readable, and one with no paste event let in a turn
  later — checks the CSS cursor follows the view's, `setSize`, the presenting views'
  `Kind::Web` surfaces — a canvas each, distinct from the window's and from
  each other, at the view's origin and size, its pixels the bounds times
  `devicePixelRatio`, letting the pointer through to the window's canvas;
  both moved by their parent's `setBounds`, a newer one above an older and the
  order `placeAbove` sets holding through a move, a scale change resizing the
  pixels with an `onResized`, and the canvas removed when its view hides, the
  window hides or the view is removed — the one answered frame, three
  `DisplayLink` ticks, and that the window's canvases go with it.
  Under node the same window must come up headless: no canvas, never shown,
  sized and resized, and the `DisplayLink` ticking on its timeout.
- `WebPageCanvasHarness` (`Tests/Graphics/WebPageCanvasHarness-Web.cpp`)
  sets `Module.canvas` to a page canvas already laid out at 480 by 360 CSS
  pixels, opens a window on it, and only then adds a presenting view to the
  content, which lays it out in `resized()`. In a page the window must keep the
  canvas's size, and the view must be laid out at it and get a canvas of its
  own; under node it exits at once.
- `WebFilesHarness` (`Tests/Graphics/WebFilesHarness-Web.cpp`) checks "Files
  the page hands over". In a page it dispatches drag events carrying a
  `DataTransfer` of `File`s on a window whose content and one child take
  file drops: the stand-in names and their folder, enter, move and exit as
  the drag crosses views, `dropEffect` for a view's acceptance, its refusal
  and a refusal of an unknown type, the drop delivered late to the view under
  it with unique names and the files' contents, and a fresh folder for a drop
  with no drag before it. It then replaces `showPicker()` to stand in for
  the user: a pick filtered by extension, read back; a cancel; and a chooser
  refused for want of a user gesture, answering nothing once, later. Under
  node a chooser answers nothing, a turn later.

Each must exit 0, and none of them links `eacp-core-nested-pump`, bar
`Console` and `ZipDemo`, which run in `ConsoleGallery` (linked with it for
its blocking demos) but never block. Three more
do, the network examples that block in `main()`, unchanged on every platform:

- `OnlineResourceDemo` (`Apps/Console/OnlineResource`) fetches
  `<server>/robots.txt` through `OnlineResource::fetch` and prints it.
- `Http` (`Apps/Network/HTTP`) makes one blocking request of each kind — a
  JSON document, a query string, custom headers, a JSON and a form POST, a
  User-Agent, a bearer token, a download to a file and a multipart upload of
  it — and exits 1 if any failed.
- `BasicHttp` (`Apps/Network/BasicHTTP`) POSTs a reflected struct as JSON ten
  times and exits 1 if any failed.

Each takes its server as an optional positional argument (`Args::Parser`),
defaulting to `https://httpbingo.org`, an httpbin-compatible host that sends
CORS headers, answers preflights for the headers they set and takes ten
requests at once, so `<app>-run` and a native run need no server of their own.
Their ctest entries get `TestServer.mjs` as a `COMPANION`, set on the target by
`Tests/CMakeLists.txt` just before `eacp_web_add_app_tests` so `<app>-run`
keeps the public default; the server answers the httpbin endpoints they use
(`/json`, `/anything`, `/headers`, `/post`, `/user-agent`, `/ip`, `/bearer`,
and `/robots.txt` with an ETag) in httpbin's shapes, so the entries run
offline. There are no native ctest entries for them, since node, which the
server needs, is not a dependency of the native tests.

Last, `ThrowFromMainHarness` and `ThrowFromMainHarnessHeadless` run a
`NESTED_PUMP` harness that throws out of `main()` from inside a nested pump,
and pass on the `Aborted(uncaught exception: ...)` line within 20 s (see
"Uncaught exceptions"). `WebNoThreadsHarness` and `WebThreadsHarness` are one
source (`Tests/Core/WebThreadModeHarness-Web.cpp`) linked against the same
`eacp-core` in each thread mode, the second `THREADS`: the first checks that
`Thread::start` refuses and `launch` falls back to the main loop, the second
that a worker is not the main thread and that its `callAsync` and `callAfter`
run on the main one. The threaded one (built only with `EACP_WEB_ATOMICS`
on) is a node entry and `WebThreadsHarnessHeadless`, a page served
`--isolated`.

WebAssembly jobs have a suite of their own, `WasmJobTests`
(`Tests/Core/WasmJob/`), linked with the nested pump and without node's file
system, so that it runs in both places: its `WasmJob` group in headless
Chrome, and all of it under node as `WasmJobNode`. What its jobs run is
`WasmJobProgram-Web.cpp`, which the same Emscripten builds as a standalone
module and `res_embed_add` embeds. `WasmJobHarness` and `WasmJobThreadsHarness`
are one app without the nested pump, in each thread mode, node and Chrome
both: a job that exits, one terminated in an endless loop and one still
running when the app quits.

The GPU runs in the browser alone. `Compute`, `AsyncCompute` and
`CpuCompute` are
WebGPU app entries (they link `eacp-gpu`): under node they say there is no device and exit 0, and
as `<app>Headless` they run their kernels on the page's device and fail on any
`WebGPU: ` line. `CpuCompute` skips its threaded CPU row where
`Platform::hasThreads()` is false, so on the web it compares the GPU against
the one-thread CPU interpreter. `PathBench` has no entry: it is a benchmark,
about 30 s in a page on an M4 Max, and would outrun the 60 s limit on
SwiftShader.

Every windowed demo of the web's `Gallery` (all of them but `HotReloadGPU`'s
and the `Apps/Web` apps, which are not demos) gets one entry,
`<demo>Headless`, from `eacp_web_add_app_tests(Gallery NAME <demo>
ARGUMENTS --demo <demo> RUN_FOR 1)`, which `Tests/CMakeLists.txt` makes for
each demo in the gallery's list, so a demo added to it is run with no test of
its own. `RUN_FOR` is for an app that never exits: there is no node entry,
and the headless one is `Launch.mjs headless ... --run-for 1`, whose page
wraps `GPUCanvasContext.getCurrentTexture` to count the frames each WebGPU
canvas presents and `GPUQueue.submit` to read each canvas back (drawn onto a
32 by 32 2D canvas in the task that drew it, the only time its texture can be
read) until one shows more than one colour. A second after the wasm is
compiled (`Module.onRuntimeInitialized`, not page load: the Gallery's 100 MB
Debug `.js` takes seconds to compile on a CI runner before `main` runs) the
page reports both, and again every 250 ms after, and the run passes on the
first report in which the app has presented a frame and one was more than a
clear colour (with `--webgpu`; without, it passes on running that long). A
demo whose first frame is slow (`ShaderWarmUp` on SwiftShader) gets 20 s
more before that fails it. It still fails on an exit with a non-zero code and
on the usual patterns, and on `page error: ` and `unhandled rejection: `
too. Most of a run is loading and compiling the Gallery; the demo itself
runs for about a second. They prove that
each demo starts, raises nothing and draws, not that it draws the right thing
or that its input works. A `WEB_THREADS` demo's `THREADS` twin is run the
same way, served `--isolated`: `ParallelFractalThreadsHeadless`, beside the
Gallery's one-thread `ParallelFractalHeadless`.

Pushes and pull requests run the headless entries of only the demos named in
`EACP_WEB_SMOKE_DEMOS` (`Tests/CMakeLists.txt`), one a feature: 2D drawing,
text, images, a WebGPU render, GPU compute, widgets, a console demo and an
animation. Every other demo's `<demo>Headless`, a demo added later among them,
is labelled `nightly`; its node entry, where it has one, and the harnesses'
entries run on every push.
(the nested pump, no node file system) and registered by
`eacp_web_discover_tests(GPUTests HEADLESS)`: its cases are listed through
node as every suite's are, and each group is an entry running
`Launch.mjs headless GPUTests.js --webgpu -- --test-group <group>`, a page of
its own; with no Chrome found it registers nothing. The whole suite in one page
takes about twenty seconds on an M4 Max.

`GPUNoPumpTests` (`Tests/GPU/NoPump/`, the `NoPump` group) is the same backend
without the nested pump, which is how a windowed app links it, registered the
same way. A case cannot wait there, so what needs the GPU's answer is started
by a prelude (`NoPump::prelude`): its own `main` runs every prelude, lets the
page's loop turn until each has called its `done`, and only then runs the
cases, which read what the preludes left. It checks that an unaligned
`Buffer::update` keeps the bytes beside it (read back through WebGPU's own
mapping), that a texture or pipeline the device refused is invalid once the
device has said so, that `supportsReadback()` is false and a refused read
leaves its destination alone, and that a snapshot is empty. Its device is
requested without `texture-formats-tier1`, `-tier2` and
`rg11b10ufloat-renderable` (`WithheldFeatures-Web.js` sets
`Module.eacpWebGPUWithheldFeatures`, which `WebGPU.js` leaves out of the
request), so the format cases meet a device without them on any adapter, and
without `timestamp-query`, so a labelled pass must draw untimed.
`FrameTimingTests-Web.cpp` (`GPUTests`, `FrameTimingWeb/`) checks the timings
where the adapter has it, and stands down where it does not.
Elsewhere in `GPUTests` a case behind a backend feature the web lacks skips
where a `Device` query says the device has none (`supportsOcclusionQueries`,
`supportsClampToBorder`, `supportsMultisampledSampleableDepth`,
`supportsTextureFormat`, `supportsRenderTarget`); those gaps are listed under
"Not there yet".

`TextTests` (120 cases, the Linux bidi shaping cases among them) and
`SVGImageTests` (23) are pages in the same way, each group in headless Chrome
with WebGPU, so the atlas uploads, the glyph and text renderers and the SVG
image cases draw on a real device. A page has no environment for
`EACP_REQUIRE_FONTS` to be read from, so `Text/fontsArePresentWhenRequired`
requires the fonts whenever the build embeds them (`EACP_TEST_BUNDLED_FONTS`,
from `EACP_WEB_DEFAULT_FONTS`): both DejaVu families must resolve to
themselves and an emoji must draw, from DejaVu Sans as a mask; the Han and
colour-emoji checks of the other platforms are not made, there being no face
for either. The shaping cases that name a family per platform use DejaVu's,
the fallback case shapes Hebrew in DejaVu Sans Mono (which has none) rather
than Han, and the weight case checks only regular against bold, the bundle
having no light face.

CI's web lane (`build-web` in `.github/workflows/build.yml`, Ubuntu,
`Debug`) runs all of this, `GPUTests` on SwiftShader (see "The GPU"). Its
`Show the WebGPU device` step runs `GPU/aDeviceIsPresentWhenRequired` in a
page and fails on `no WebGPU device`,
because `EACP_REQUIRE_GPU` cannot reach a page's environment. A few cases
fail on SwiftShader and pass on Metal, and the lane excludes them by name.
It configures with `-DEACP_WEB_TEST_CASE_GROUPS="PackedHalf;Intrinsics"`, so
those two groups are one ctest entry per case and only their failing cases
are left out: the four packing cases of `PackedHalf`
(`packHalf2RoundTripsEveryPattern`, `writeHalf2IsThePackedStore`,
`writeHalf4IsTheWidePackedStore`, `packHalf2NarrowsAsItsBackendRounds`) and
`Intrinsics/errorFunctionIsOddAboutZero` get bit patterns from SwiftShader
that are not the exact ones they check for. `Formats` is still left out
whole. Its RG16Unorm and RGBA16Unorm textures need `texture-formats-tier1`,
which SwiftShader lacks, and used to throw in the page and hang it until the
300 s timeout. The backend now refuses such a texture or pipeline up front,
but refusing alone only turns the hang into a failure, the cases checking
that the texture is valid. They now also skip a format `supportsTextureFormat`
or `supportsRenderTarget` refuses, which may be enough, but the group has not
yet been seen green on SwiftShader, so it stays out until it is.

## Not there yet

- **Graphics.** Windows, views, input, the GPU, text, UI and SVG are there,
  but no 2D `Context`, so of `Apps/GPU` only the examples with no 2D overlay
  build. No colour emoji or CJK face is
  bundled, and the in-window menu bar is not drawn. No `Magnify` from a
  pinch (a view takes both fingers as touches and works it out), no
  gamepad rumble or player lights, and image cursors are the arrow. A view canvas is not clipped to
  its parent's bounds or the window canvas's, as a subsurface is not either,
  and a CSS transform on the window canvas is not followed. A canvas size the page or full
  screen imposes skips the window's size constraint. Desktop-sized layouts
  (`WidgetGallery`) overlap in a short canvas. The component-tier
  `Apps/Graphics` apps build on the web but are still kept off Linux
  (`EACP_HAS_TEXT AND NOT LINUX` in `Apps/CMakeLists.txt`), where they have
  never been built.
- **GPU gaps.** No occlusion queries, GPU mip generation,
  layered rendering, count-driven indirect draws, border-colour sampling,
  multisampled sampleable depth, storage binds off WebGPU's 256-byte offset
  grid, hardware ray queries (`Device::supportsRayQueries()` is false: a
  program that traces runs eacp's compute fallback instead, with the same
  hits, see `Lib/eacp/GPU/README.md`, "The compute fallback"), or
  worker-thread `Device`s; every
  `Device` shares the page's one
  device and queue. A canvas's `copyDrawable` works only with `setReadableDrawable`,
  and there is no `Buffer::readAsync` for an app without the nested pump.
- **Roadmap.** In rough order: CSS cursors, downloads (the save chooser),
  a folder chooser (`webkitdirectory`), a menu bar; `WebView` as an `<iframe>`
  with a `postMessage` bridge for `ScriptHost`; a Canvas2D `Context`
  (`EACP_HAS_CONTEXT`), for the `Apps/GPU` overlays; the camera
  through `getUserMedia` (`EACP_HAS_CAPTURE`) and video through WebCodecs
  (`EACP_HAS_VIDEO`);
  threads beyond what `THREADS` gives (below). Servers, sockets, IPC, plugins and
  Core ML stay out for good.
- **Known and left alone.** `TaskGroup::wait()` from a task can still return
  early when the group's remaining task is further up the same stack. The
  network examples' defaults depend on httpbingo.org staying up and
  CORS-friendly; their ctest entries do not. `ThreadPool::stop()` resetting
  `mainThreadRunPending`, and a pending `callAfter` no longer keeping node
  alive after `main()` returns, have no test.
- **Persistence.** Only the app data directory survives a reload (see
  "Files"); the cache and temporary directories, and the rest of the file
  system, do not. Two tabs of one origin writing it at once are not
  reconciled, the last write-back wins. Persistence has run in Chrome alone,
  and in a `THREADS` executable not at all: a threaded build runs `preRun` on
  the main thread only, and a worker's file calls are proxied to it, where the
  mount is, but that is untried.
- **Threads.** `THREADS` executables exist (see "Threads"), but
  `EACP_HAS_THREADS` is still off for the web, so the thread, pool and mutex
  suites and the network's threaded paths are not built there. `web-gallery`
  is for static hosts, which cannot be made to send the isolation headers,
  so it lists no `THREADS` app and its Gallery copy of a `WEB_THREADS` demo
  is one-thread. `defaultThreadCount()` can ask for more threads than
  `EACP_WEB_PTHREAD_POOL_SIZE` prestarts, and blocking waits on the
  browser's main thread busy-wait rather than being kept off it; each app
  avoids both itself. A `WEB_THREADS` demo's twin does not get what
  `eacp_demo_target` or `res_embed_add` adds to the demo.
- **Native surfaces of a page.** Files are picked and dropped as copies,
  never in place, and a drag names its files only once dropped (see "Files
  the page hands over"); no folders, no save chooser and no drag out of the
  page. Opening files is the stub above; the clipboard is text only (see
  "Clipboard"), and alerts are an in-page dialog (see "Alerts").
- **Browsers.** Headless Chrome, through the `<app>Headless` entries, is the
  only browser anything has run in, beside node; Firefox and Safari are
  untried. The nested pump has run in Chrome (`GPUTests`, the `NESTED_PUMP`
  GPU examples), and WebGPU on macOS's Metal adapter and Chrome's SwiftShader
  on Linux.
- **Not yet verified.** A `devicePixelRatio` change while running (zoom, a
  move between displays): 2x was checked only as a launch flag. Trusted input
  in a visible browser, full screen and pointer lock (which need a user
  gesture): only synthesised events in headless Chrome, and none at all in
  the windowed gallery demos, whose entries only start them and watch them
  draw. A real file chooser and a real drag from the desktop: the chooser
  and the drops ran only through `WebFilesHarness`'s stand-ins, in headless
  Chrome. A `GPUView` resize,
  scale change, transparency and MSAA on a real page; `HotReloadGPU` beyond a
  static check. Release web builds of the GPU suite, and the after-exit test
  patterns there (they print nothing in Release). In a browser, only the
  network app entries ran: the timeouts other than the whole-request one,
  cancel, the size limit, resume, zip unpacking and the WebSocket failure
  paths pass under node only. A node 24 list passed as `EACP_WEB_TEST_NODE`;
  the no-Chrome `STATUS` path, the Chrome search on Windows hosts, and
  `Launch.mjs browser` (`<app>-run`) on Windows and Linux.
