# The Linux backend

Linux draws through Wayland or X11, Vulkan and FreeType, and it is on wherever
the graphics modules are built — `EACP_HAS_DRAW`, `EACP_HAS_GPU` and
`EACP_HAS_TEXT` are true there exactly as they are on Apple and Windows (see
[Build.md](Build.md) for the capability variables). What it does not have is
the platform's own 2D tier, `EACP_HAS_CONTEXT`. This page is the account of
what the backend is and how to run it; `Lib/eacp/GPU/README.md`'s "Linux"
section is the Vulkan half in detail, and `CLAUDE.md` is the file-by-file
map of the window-system seam.

## What it is

The backend is three things. An `eacp-graphics` with two window systems in
it: on Wayland a `Window` is a `wl_surface` with an xdg-shell
toplevel decorated by libdecor, the view tree, hit-testing and input routing are
the portable ones with the seat's pointer and keyboard translated into them
through xkbcommon, a `GPUView` gets a `wl_subsurface` of its own kept at its
bounds and scaled by the compositor's fractional scale, `Display` reports the
first output, mouse lock goes through pointer-constraints, `setFullScreen` is
libdecor's full screen (the xdg-shell request) with `isFullScreen` read back
from the configure that grants it, the clipboard is a
`wl_data_device` on the seat (text and `text/uri-list`, installed into
`Core`'s `Clipboard` through a backend hook so `eacp-core` still links no
Wayland), a compositor that goes away mid-session tears every window down
through the same `onLost` path a hidden view takes and leaves the process
running headless, and the display's connection is pumped by eacp's own event
loop. What a window cannot do there is what the protocol has no words for — a
position, a raise, an icon — and the file says so where it matters. On X11 a
`Window` is an xcb toplevel — no Xlib anywhere — carrying the ICCCM and EWMH
properties a window manager reads, with an `xcb_create_window` child per
presenting view, the keymap taken from the server through `xkbcommon-x11` so
layouts and dead keys behave as they do on Wayland, mouse lock as a pointer
grab and a warp to the centre, full screen as a `_NET_WM_STATE_FULLSCREEN`
request that only a window manager grants (a bare Xvfb leaves the window a
window), and frames paced by a timer at the RandR mode's
rate because X11 has no frame callback — re-rated when a RandR change moves
that rate; a position is a real one there, the display's scale is `Xft.dpi`
over 96 read from the root's `RESOURCE_MANAGER` and followed when it changes,
kept as a fraction so 150% is 1.5, an
`EmbeddedView` is an `xcb_create_window` child of a window id its host owns
whose scale is whatever that host says, and
the clipboard is the `CLIPBOARD` selection owned by a 1x1 window that is never
mapped, so a copy needs neither a toplevel nor keyboard focus to take it (text
and `text/uri-list`, `TARGETS`, INCR on the receiving side, behind the same
backend hook as the Wayland one). Both backends sit behind one window-system seam
(`LinuxWindowSystem`, `LinuxWindowNative`, `LinuxWindowSurface`,
`ViewSurfaceBackend`, `LinuxInput`, `LinuxSeat`) and both are compiled into
every copy, so which one a window gets is a runtime decision:
`EACP_WINDOW_SYSTEM=wayland|x11` overrides, and otherwise a plugin copy takes
X11 while a standalone app takes Wayland when a compositor answers and X11 when
none does. That embedded surface, together with an event loop that is one `epoll`
descriptor with a pump (`getEventLoopFd`, `pumpEventLoop`) a plugin host's own
loop can drive, is what audio-plugin hosting on Linux needs —
`Apps/Plugins/X11Host` and `X11Plugin` run the whole path in-tree, a window id
and four C functions apart. When the host is itself an eacp app even those
four are not needed: the copy running the root loop advertises a bridge in the
process environment, a copy loaded from a dynamic library attaches its
descriptor to it on the first thing it defers, and its windows, timers and
`callAsync`s then run off the host's loop with no code on either side —
`Apps/Plugins/PluginHost` and `DemoPlugin`, now a `GPUView` pair, show it. A Vulkan backend under it: everything from `Device`
to `RenderPass` is real, the drawable `Frame` renders
into a swapchain image and presents it, and `GPUView` owns that swapchain —
mailbox or FIFO, frames in flight, rebuilt on resize and `OUT_OF_DATE`, with
continuous rendering paced by the compositor's frame callbacks on Wayland and
by that same timer on X11 rather than by a clock of the renderer's own — beside
the off-screen render-and-read-back path every pixel test rides. And a text
stack beside them: `eacp-text`'s glyph rasterizer on FreeType, HarfBuzz and
fontconfig, so `Sprites`, `UI` and `SVG` build and run
too — a whole widget tree, its text, its images and its SVG documents drawn
inside one `GPUView` through the coverage rasterizer and the glyph atlas.

What Linux still does not have is the platform's own 2D tier. There is no
`Graphics::Context` and no `Graphics::Font` — `Path` exists, but only as
recorded geometry — so the retained `ShapeLayer`/`TextLayer` and the views over
them, `TextInput` and the tray are absent or honest stubs, and the menu bar is
drawn by the component tier (below). The image
codecs are there all the same: `Image/Image-Linux.cpp` decodes and encodes PNG
and JPEG through stb_image and stb_image_write (`CMake/FindStb.cmake`, fetched
by CPM), so `Image::decode`, `load`, `encode` and `save` behave as on the other
platforms. `SVG` loses nothing to that: its one renderer on every platform is
`SVGComponent`, and the recorded `Path` is what its path parser builds. Under `EACP_HEADLESS=1`, or with neither display server to
reach, every window is built and never shown and every GPU test still runs on
Mesa's lavapipe with no display server at all; the window and present tests run
for real under a headless Weston, and again under an Xvfb for X11, which is
where input is exercised — Weston's headless backend has no seat and Xvfb has
one.

## Menu bar

Neither Wayland nor X11 has a menu protocol, so `setApplicationMenuBar` draws
the bar in the window, under the title bar, the way Qt and GTK applications
draw their own. The `Graphics::MenuBar` is the one handed to macOS and Windows.

The halves split on text. `eacp-graphics` has none on Linux, so it owns
everything that is not drawing (`Menu/Menu-Linux.cpp`, `Menu/LinuxMenuBar-Linux.h`):
the bar's view is a second root bound to the window beside the content view
(`LinuxWindowSurface::menuBarView`), and `LinuxWindowSurface` routes pointer
events between the two by position, in each root's own coordinates, a press
keeping its root until the release. The content view is laid out
`contentTop` points down, and every size the app sees — `WindowOptions::width`
and `height`, `Window::getSize` and `setSize`, `onResize`, `sizeConstraint`,
the minimum — is the content's, so installing a bar grows the window by its
height rather than shrinking the content, as on Windows; a maximised or full
screen window keeps its size and the content gives. The minimum and the pin on
a fixed-size window are told to libdecor and to `WM_NORMAL_HINTS` in surface
terms; the X11 aspect hint is dropped under a bar, `sizeConstraint` still
holding the ratio. `eacp-ui` draws: `UI/Widgets/MenuBarPresenter-Linux.cpp`
registers a presenter with `setLinuxMenuBarPresenterFactory` at static
initialisation, and the target's `--undefined=eacpUILinuxMenuBar` link option
keeps that file in every program that links `eacp-ui`. Its view is a
transparent `ComponentHost` holding a `UI::MenuBarComponent`. A program with no
`eacp-ui` gets the shortcuts and no bar.

Each menu becomes a `PopupMenu` as it opens, so ticks and greying are read at
that moment. While one is open the pointer crossing another title opens it,
Left and Right step across menus (`PopupMenuOptions::onPointerOutside` and
`onSideStep`), Escape closes it, and so does a click anywhere else: the window
treats the menu as modal (`menuBarModal`), so that click reaches nothing
beneath, and the window losing focus closes it too. The menu is drawn inside
the window — the bar's tree grows down over the content while it is open, as
far as the open menu and its submenus need — so it cannot reach past the window's edge, and
in a short window it scrolls. On Wayland the content shows through the
transparent tree around the menu. On X11 it does not: a presenting view is a
child window of the toplevel's own visual, and child windows are not blended,
so the band beside an open menu shows the tree's clear colour until the menu
closes. Popup surfaces (`xdg_popup`, an override-redirect window) would lift
both limits and are not built yet.

Shortcuts are bound by the window, not by the focused view: every key goes
through `LinuxWindowSurface::keyFilter` before the content sees it, an open menu
takes every key, and otherwise `findShortcutItem` (`Menu/MenuCommands.h`) picks
the first enabled item whose shortcut matches, read as `acceleratorText` prints
it — `command` is Ctrl here, while `Keyboard` keeps reporting Super as
`command` everywhere else — and runs it in place of the key. A single
character is matched against the key's unmodified character, so a shortcut on a
non-Latin layout does not fire. `standardApplicationMenu` is "File" holding
Quit (Ctrl+Q), and `standardEditMenu` is empty, so the bar leaves it out.
`Tests/Graphics/MenuBarTests-Linux.cpp` covers the window half with a stand-in
presenter, `Tests/UI/MenuBarComponentTests.cpp` the bar, and
`Apps/UI/MenuBarDemo` shows one.

## Hosting a plugin's editor

The other direction from `EmbeddedView` is a host showing somebody else's
editor in its own layout, which on Linux means an X11 window: VST3 hands an
editor `kPlatformTypeX11EmbedWindowID`, and CLAP's GUI API names `x11`. Two
things in eacp cover it.

`NativeChildSurface` is a `View` whose `getNativeParentHandle()` is an X11
window id (widened into the pointer) for the editor to parent its own window
into. The id is an XEmbed embedder: a client created inside it or reparented
into it is sized to fill it and kept at that size (its own resize requests
come to the container, as they do to GtkSocket, and are answered with the
container's size), mapped or unmapped as the `XEMBED_MAPPED` bit of its
`_XEMBED_INFO` says, sent `XEMBED_EMBEDDED_NOTIFY` once it has that property
(even when it sets it after arriving, as `gtk_plug_new(id)` does), and given
the X focus when it sends `XEMBED_REQUEST_FOCUS`. It is told
`XEMBED_WINDOW_ACTIVATE` and `XEMBED_WINDOW_DEACTIVATE` as the window the
surface is in gains and loses the focus, and `XEMBED_FOCUS_OUT` when the
focus leaves it — a click in the host's own views takes the keys back, and the
toplevel does not count focus on the client as its own. The container follows the view's bounds
(an ancestor's move included), its visibility and its window's scale, stays the
same id when the view is hidden or moved to another window, and lets a client
still inside go — unmapped, reparented to the root — when it is destroyed, so
an editor torn down after it can still destroy its own window. Presses the
client leaves unselected stop at the container; keys go on up to the window it
is in, and `onUnhandledKey` is not called. Include
`<eacp/Graphics/Window/NativeChildSurface.h>` directly: the `Graphics.h`
umbrella keeps it under `EACP_HAS_CONTEXT`.

A VST3 editor on Linux is measured in pixels: its `ViewRect`s and
`IPlugViewContentScaleSupport::setContentScaleFactor` both want the scale of
the container. `backingScale()` is that factor, native pixels per point: the X11
window's scale, which is `Xft.dpi` over 96 for a toplevel and whatever
`EmbeddedView::setPixelsPerPoint` said for an embedded surface, and 1 while the
surface is in no window. `onBackingScaleChanged` fires when it would answer
differently from the last time it was asked — the display's `Xft.dpi` changed,
the embedder's scale changed, or the surface entered a window of another scale
— so a host multiplies the view's bounds by it, tells the editor the new factor
and resizes it in that callback. The same pair exists on macOS (the window's
`backingScaleFactor`) and Windows (the window's DPI over 96).

There is no X11 embedding inside a Wayland surface, so the handle exists only
in an X11-backed window — a toplevel on the X11 backend, or an
`EmbeddedView` — and is null in a Wayland window (logged once) or a headless
one. A standalone app takes Wayland when a compositor answers, so a host that
shows X11 editors asks for the X11 backend with `EACP_WINDOW_SYSTEM=x11`,
either in its launch environment or with `setEnv`
(`Core/Utils/Environment.h`) at the top of `main`, before its first window;
under a Wayland session that is XWayland, which is how Linux plugin hosts run
today. VST 3.8's native Wayland embedding is not implemented.

`Threads::FdWatcher` (`Threads/EventLoop-Linux.h`) is the run-loop half: it
calls back on eacp's loop thread whenever a descriptor is readable, from
construction to destruction, which is VST3's
`IRunLoop::registerEventHandler`/`unregisterEventHandler`. Several watchers
may share one descriptor — two instances of a plugin sharing one display
connection do — and destroying one leaves the others. `IRunLoop::registerTimer`
is a `Threads::Timer` built with `Time::MS`.

## Gamepads

`GameInput`'s gamepads come from evdev (`Input/GameInput-Linux.cpp`), with no
new dependency: one reader thread per process opens every `/dev/input/event*`
that reports `BTN_GAMEPAD`, follows hotplug through an inotify watch on
`/dev/input`, and feeds every `GameInput` as XInput's poll thread does on
Windows. Keys and mouse stay the window's. The buttons are the kernel's
positional codes from its gamepad protocol, with the face buttons swapped back
for the drivers that send them by label (xpad, xpadneo, and an Xbox pad over
Bluetooth); the right stick and the triggers are found among the axis pairs the
drivers use (`ABS_RX/RY` or `ABS_Z/RZ`, `ABS_Z/RZ` or `ABS_BRAKE/GAS`, and
`BTN_TL2/TR2` as on-or-off triggers where there is no analog one, as on a
Switch Pro Controller); the d-pad is the hat or the `BTN_DPAD_*` buttons. The
axes are raw, normalised over the range the driver reports, with no deadzone,
as on the other platforms. Pads that the kernel presents as a joystick
(`BTN_TRIGGER` and no `BTN_GAMEPAD`, some generic USB pads) are not picked up.

A process can read a pad only if the node is the user's to open. A desktop
session grants that through systemd's uaccess ACL, which udev applies to
everything it classifies as a joystick; without a session (over ssh, a
service, a kiosk) the user has to be in the group that owns the nodes, usually
`input` (`sudo usermod -aG input $USER`, then log in again). A pad that is
there but cannot be opened is logged once, naming the node, and otherwise
ignored. `GameInputTests-Linux.cpp` drives a virtual pad through `/dev/uinput`
when that is writable and skips otherwise; a desktop session grants it where a
udev rule tags `uinput` for uaccess, as KDE Connect's and Steam's do.

## Dependencies

The Vulkan half needs no new build dependency: the headers, `volk` and the
allocator are fetched by CPM, and the loader is opened by name at runtime, so
all a machine needs to run it is a driver — `mesa-vulkan-drivers` is enough, and
its software rasterizer is what CI uses. `EACP_VK_SOFTWARE=1` asks for that
device by preference; `EACP_REQUIRE_GPU=1` turns "no device" from a suite that
silently skips into a suite that fails. The Wayland, X11 and text halves are
found the way libcurl is, by pkg-config against the machine's own libraries:
`libwayland-dev wayland-protocols libwayland-bin libxkbcommon-dev
libdecor-0-dev libxcb1-dev libxcb-xkb-dev libxkbcommon-x11-dev
libxcb-randr0-dev libxcb-xfixes0-dev libxcb-cursor-dev libxcb-icccm4-dev
libxcb-xinput-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev
pkg-config` on Debian/Ubuntu,
`weston` and `xvfb` to run the window tests without a desktop
(`Scripts/with-weston` and `Scripts/with-xvfb`, which are also `with-weston` and
`with-xvfb` in the image; `with-weston` takes Weston's GL renderer where a
`/dev/dri/renderD*` node exists, since a hardware Vulkan device cannot present
to the no-op one, falls back to no-op otherwise, and
`EACP_WESTON_RENDERER=gl|noop` forces one) with `libxcb-xtest0-dev` for the X11 suite's own
synthetic input, and fonts for the text tests to resolve —
`fonts-dejavu-core fonts-dejavu-extra
fonts-droid-fallback fonts-noto-color-emoji`. Bitmap (CBDT/sbix) and COLRv0
colour fonts draw in colour through FreeType; a COLRv1-only one, such as
Fedora's Noto Color Emoji, needs HarfBuzz 13 or later with its `harfbuzz-raster`
library, which `CMake/FindLinuxText.cmake` links when pkg-config finds it
(`-DEACP_USE_HB_RASTER=OFF` declines it) — without it those glyphs come back
as masks, empty for Noto. `EACP_REQUIRE_DISPLAY=1` does for
the display server what `EACP_REQUIRE_GPU=1` does for the device, and
`EACP_REQUIRE_FONTS=1` does it for the fonts, which is the third way a suite can
report green by skipping everything.

A hardware Vulkan driver presents only through DRI3 on X11 and
`zwp_linux_dmabuf_v1` on Wayland. Xvfb has no DRI3, and headless Weston's
default renderer uses no GPU and offers no dmabuf, so on a machine with a GPU
both harnesses would leave every `GPUView` dark (Mesa reports no surface
support on X11, and fails the Wayland surface with
`VK_ERROR_SURFACE_LOST_KHR`). `with-weston` therefore starts Weston with its GL
renderer wherever a DRM render node exists, so the driver presents through
dmabuf as it does to a desktop, and falls back to the no-op renderer when that
one cannot start (`EACP_WESTON_RENDERER=gl|noop` forces one); `with-xvfb` always sets
`MESA_VK_WSI_DEBUG=sw`, Mesa's software presentation, which copies each image
through shared memory. Lavapipe presents that way regardless, so CI is
unchanged. Outside the harnesses a `GPUView` on such a server logs once per
window that it cannot present, and renders off-screen only.

The HTTP client is libcurl on Linux, so a build needs its development headers
too (`libcurl4-openssl-dev` on Debian/Ubuntu).

The `WebView` module needs a WebKit: WebKitGTK 4.1, 2.40 or later
(`libwebkit2gtk-4.1-dev` on Debian/Ubuntu, `webkit2gtk4.1-devel` on Fedora),
for the default backend, or WPE WebKit 2.0 (`libwpewebkit-2.0-dev`, Debian
only) for the other. Without either the module is left out, or the configure
fails under `-DEACP_REQUIRE_WEBVIEW=ON`. See "WebView" below.

## WebView

`WebView` on Linux has two backends over one engine layer, and the configure
picks one: `EACP_LINUX_WEBVIEW_BACKEND` is `auto` (the default: `gtk` where
pkg-config finds `webkit2gtk-4.1`, else `wpe`), `gtk` or `wpe`, and the choice
lands in `EACP_LINUX_WEBVIEW` with a `STATUS` line naming it.

- **gtk** — WebKitGTK 4.1 in a helper process, `eacp-webkit-helper`, its page
  embedded into eacp's X11 window over XEmbed. Every distribution packages
  WebKitGTK 4.1 (Ubuntu 24.04 ships 2.52, Debian 13 and Fedora 2.54), so this
  is the backend an application ships on.
- **wpe** — WPE WebKit 2.0 in process, its frames presented through a child
  `GPUView`. Only Debian packages WPE WebKit 2.0, and it has no input yet; it
  is the route to a WebView in a native Wayland window.

### The engine layer

`WebView-Linux.cpp` is the engine-agnostic front: it maps `WebView::Options`
to engine settings, runs the `trustedOrigins` check on script messages, serves
`Options::schemes` and `streamingSchemes` (range reads included, the reader on
the shared thread pool), chooses between embedded resources and the dev
server, decides popups and routes the bridge's messages. It talks to an
`Engine` (`WebView/Engine/Engine.h`) in commands and events, plain reflected
structs in `Engine/Protocol.h` — `CreateView`, `LoadURL`, `EvaluateScript`,
`SchemeResponseHead`/`Data`/`End`, ... one way; `NavigationFinished`,
`ScriptMessage`, `SchemeRequest`, `UnhandledKey`, ... the other — and nothing
in it calls WebKit. All the WebKit GLib calls are `Engine/WebKitEngine-Linux.cpp`,
one source compiled against `<webkit2/webkit2.h>` (`EACP_WEBKIT_GTK`) or
`<wpe/webkit.h>` (`EACP_WEBKIT_WPE`), with `Engine/WebKitCompat-Linux.h`
covering where the 4.1 API and WPE 2.0's differ (the script-message signal's
value type, the network session against the web context, downloads, the
context menu). `InProcessEngine` hands the structs straight to it; `RemoteEngine`
writes them to a socket. A frame on the wire is two 32-bit little-endian byte
counts, then the message as JSON tagged by its type's name, then its raw
`body` (scheme data, a snapshot's PNG), and a header claiming more than the
reader's limits fails the stream for good. The protocol and `RemoteEngine` are
`eacp-webkit-protocol`, built on every Linux build whether or not a WebKit is
installed, so `WebEngineProtocolTests` (every message through the encoding, a
split and a corrupt stream, `RemoteEngine` over a socketpair with the test
playing the helper) runs with no WebKit and no display.

### The GTK backend

`eacp-webkit-helper` (`Engine/WebKitHelper-Linux.cpp`) links `webkit2gtk-4.1`
and is the only thing that does: no eacp library or application brings GTK
into its process, which matters for a plugin in a host that loads GTK itself.
`GtkBackend-Linux.cpp` starts one per `WebView` with `posix_spawn`, handing it
one end of an `AF_UNIX` socketpair as descriptor 3 (`--fd 3`); the eacp end is
a `Threads::FdWatcher`, so it is pumped by `run()`, `runFor()` and a plugin
host's `pumpEventLoop()` alike, and writes the socket will not take yet are
queued rather than blocking the loop. The helper is found through
`EACP_WEBKIT_HELPER` when that names it, else beside the module this copy of
eacp is in (`Plugins::getProductModulePath()`, so an app and a plugin bundle
each carry their own), else where the build tree built it. It runs
`gtk_main`, exits when the socket closes and with its parent
(`PR_SET_PDEATHSIG`), and is reaped from the loop with `WNOHANG`, sent
`SIGTERM` and then `SIGKILL` if it lingers, so nothing ever waits on it. A
helper that cannot start — not installed, no X server — fails the view: it
logs why, and every script or snapshot asked of it is answered with an error.
One that dies after making its view does the same for the requests still
open, fires `onNavigationFailed` and hides its surface, so its last frame does
not stay on screen.

The page starts in a `GtkOffscreenWindow`, which is all a `WebView` in no X11
window ever gets: it loads, runs scripts and takes snapshots with nothing on
screen. Once the `WebView` is in an X11 window, the surface — a
`NativeChildSurface` filling it — sends `EmbedInto` with its container's id
and the helper moves the view into a `GtkPlug` made inside it, which the
container embeds as any XEmbed client (see "Hosting a plugin's editor" above:
the sizing, the focus messages and the activation all come from there). The
page's window is the helper's, so the mouse and keyboard reach WebKit straight
from the X server; a click into it comes back as `ContentFocusChanged`, and a
key the page leaves unhandled comes back as `UnhandledKey` (keysym, X keycode,
GDK state and text), which with `forwardUnhandledKeys` goes to
`onUnhandledKeyEvent` and then up the `WebView`'s parents. WebKitGTK takes its
scale from the display once, at startup, so the helper turns the difference
between that and the window's scale (`SetScale`) into zoom on top of the
page's own, and the page is laid out in the window's points at any scale.
WebKit's bubblewrap sandbox cannot start in an unprivileged container; set
`WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1` there, and nowhere else.

### The window system

A page can only be embedded in an X11 window, so a copy that links
`eacp-webview` on the GTK backend prefers X11: `GtkBackend-Linux.cpp` calls
`linuxPreferX11()` (`Window/LinuxWindowSystem-Linux.h`) from a static
initialiser, kept in every link by `--undefined=eacpWebViewLinuxPrefersX11`,
and a standalone app then takes X11 even where a Wayland compositor answers,
as a plugin copy always does. On a Wayland desktop that means XWayland.
`EACP_WINDOW_SYSTEM` still wins: a `WebView` in a Wayland window keeps its page
off screen and logs once, naming `EACP_WINDOW_SYSTEM=x11`.
`WebView::isRuntimeAvailable()` is true where the helper is found, `DISPLAY` is
set and the preferred window system is not Wayland. What a user's machine
needs is therefore WebKitGTK 4.1 installed and an X server or XWayland.

### The WPE backend

The WPE backend is WPE WebKit through its 2.0 Platform API, the same
`WebKitEngine` run in process (`InProcessEngine`, linking `eacp-wpe` PRIVATE,
so no eacp header sees a GLib or WebKit one). `WpePlatform-Linux.cpp` subclasses
`WPEDisplay`, `WPEView` and `WPEToplevel` in-process — no window-system
connection — so every frame WebKit renders arrives as a shared-memory buffer
(B, G, R, A, premultiplied) that `WpeFrame-Linux.cpp` keeps as the view's last
frame, paced the way WPE's own headless view paces them. `GLibPump-Linux.cpp`
runs GLib's default main context from eacp's loop as one loop source — an epoll
set of GLib's poll fds plus a timerfd armed to its next timeout — so WebKit runs
under `run()`, `runFor()` and `pumpEventLoop()` alike.

On screen, the page is a `GPUView` child filling the WebView
(`WebViewSurface-Linux.cpp`): it presents through the GPU module's own
swapchain on the view's Wayland subsurface or X11 child window, so there is no
second swapchain owner, and draws the last frame as one textured quad with
blending off (premultiplied, matching the `PRE_MULTIPLIED` composite alpha a
transparent `GPUView` asks for; where the surface offers only opaque, the
page's alpha is dropped). The whole frame is uploaded each time; damage
regions are not used. While the view has a surface, WebKit's next frame waits
for this one's present: a new frame starts the child's continuous loop, paced
by the compositor's frame callbacks or the X11 pacer, the present reports the
buffer rendered to WPE on the next loop turn, and two ticks with nothing new
stop the loop, so a static page asks for no frames. A buffer is copied out
the moment it arrives, so it is never released under an upload. With no
surface — headless, hidden, not yet mapped — the frame clock above paces it as
before, and it also stands in, after a quarter of a second, for a present that
never comes. The WebView's bounds and its window's scale (and changes to it)
reach `wpe_view_resized` and the toplevel's scale; showing and hiding map and
unmap the WPE view.

Input is not wired yet: the child sets `ignoresMouseEvents` and never takes
focus, so pointer events already route to the WebView itself (its `mouseDown`
and friends are empty) and keys reach it once it is focused; feeding them to
`wpe_view_event` is what remains. `takeSnapshot` comes from the last frame
rather than from the engine.

### What works

| Feature | GTK | WPE |
| --- | :---: | :---: |
| Navigation, history, the navigation and title callbacks | done | done |
| `evaluateJavaScript`, `callJS`, message handlers with the `trustedOrigins` check, user scripts | done | done |
| `Options::schemes`, `streamingSchemes` (range reads), `Options::Embedded` and the dev server | done | done |
| Zoom, user agent, transparent background, ephemeral session | done | done |
| `takeSnapshot`, `driveOffscreenAnimation` | done | done |
| Popups (`onNewWindowRequested`, `loadDeclinedPopupsInline`), `onClose`, external URLs | done | done |
| Downloads, into the Downloads directory | done | done |
| `debugConsole` (the inspector), the default context menu | done | setting only |
| On screen | XEmbed `GtkPlug` | child `GPUView` |
| Mouse, keyboard, `focusContent`, `forwardUnhandledKeys` | done | not yet |
| A crashed web process or helper reported through `onNavigationFailed` | done | done |
| File drags in and out (`armFileDrag`, `fileDragEnter`) | not yet | not yet |
| `armWindowDrag`, window controls | not yet | not yet |
| A page in a Wayland window | n/a (X11 or XWayland) | done |

### Tests

`WebViewTests` builds from the same sources on both backends.
`eacp-webview-test-main` makes it headless, which on the GTK backend still
needs an X server — the helper opens one for its off-screen window — so there
every group carries the ctest label `webview-x11` and the
`eacp-linux-display` lock, and runs under `Scripts/with-xvfb`; without a display
its cases fail rather than skip. `Tests/WebView/WebViewGtkTests-Linux.cpp`
(group `WebViewGtk`, a plain non-headless `main`, the same label and lock) is
the GTK backend's own: the page in a helper process, embedded in a real X11
window and following the `WebView`'s bounds, a crashed and a missing helper,
the helper ending with its view, keys the page leaves unhandled coming back
(XTest), zoom and navigation, and layout in points at any scale.
`Tests/WebView/WebViewPresentTests-Linux.cpp` (group `WebViewPresent`, the WPE
backend's, its own non-headless binary under the same lock) reads the
swapchain image back to check the page's colour, a transparent page's
premultiplied alpha, a resize, a hide and show, and that a static page goes
idle while an animated one keeps presenting. WebKit's bubblewrap sandbox
cannot start in an unprivileged container; set
`WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1` there.

## Building without it

`-DEACP_BUILD_GRAPHICS=OFF` builds the portable half on Linux as on any other
platform — `Core`, `Network`, the shader EDSL and emitters, the CPU
compute interpreter, the ML graph builder — and is the only switch that turns
the graphics modules off; there is no Linux-specific one. How CI builds and
tests the backend, and the Docker commands that reproduce its three steps, are
in [Build.md](Build.md).

## Environment variables

| Variable | What it does |
| --- | --- |
| `EACP_WINDOW_SYSTEM=wayland\|x11` | Overrides the backend a window gets. Otherwise a plugin copy, and an app linking the GTK `WebView`, takes X11, and any other standalone app takes Wayland when a compositor answers, X11 when none does |
| `EACP_WEBKIT_HELPER=<path>` | The `eacp-webkit-helper` the GTK `WebView` starts, instead of the one beside the module or in the build tree |
| `WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1` | WebKit's own: turns off its bubblewrap sandbox, which cannot start in an unprivileged container. For tests only |
| `EACP_HEADLESS=1` | Builds every window with no surface and never shows it; the GPU tests still run on lavapipe with no display server |
| `EACP_VK_SOFTWARE=1` | Prefers a CPU Vulkan device (Mesa's lavapipe), mirroring `EACP_D3D12_WARP` |
| `EACP_VK_VALIDATION=1` | Enables `VK_LAYER_KHRONOS_validation` with a debug-utils messenger that logs |
| `EACP_X11_NO_XI2=1` | Refuses XInput 2, so the X11 backend takes the core pointer path |
| `EACP_REQUIRE_GPU=1` | Makes `GPUTests` fail rather than self-skip when no device came up |
| `EACP_REQUIRE_DISPLAY=1` | Makes the window and present tests fail rather than self-skip without a display server |
| `EACP_REQUIRE_FONTS=1` | Makes the font tests fail rather than self-skip when fontconfig resolves nothing |
