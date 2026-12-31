# The Linux backend

Linux draws through Wayland or X11, Vulkan and FreeType, and it is on wherever
the graphics modules are built — `EACP_HAS_DRAW`, `EACP_HAS_GPU` and
`EACP_HAS_TEXT` are true there exactly as they are on Apple and Windows (see
[Build.md](Build.md) for the capability variables). What it does not have is
the platform's own 2D tier, `EACP_HAS_CONTEXT`. This page is the account of
what the backend is and how to run it; `Lib/eacp/GPU/README.md`'s "Linux"
section is the Vulkan half in detail, and "Source map" below is the
file-by-file map of the window-system seam.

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
`X11Host` and `X11Plugin` (`Apps/Plugins`, `Gallery --demo X11Host`) run the
whole path in-tree, a window id
and four C functions apart. When the host is itself an eacp app even those
four are not needed: the copy running the root loop advertises a bridge in the
process environment, a copy loaded from a dynamic library attaches its
descriptor to it on the first thing it defers, and its windows, timers and
`callAsync`s then run off the host's loop with no code on either side —
`PluginHost` and `DemoPlugin` (`Gallery --demo PluginHost`), now a `GPUView`
pair, show it. A Vulkan backend under it: everything from `Device`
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
them and `TextInput` are absent or honest stubs, and the menu bar is
drawn by the component tier (below). The image
codecs are there all the same: `Image/Image-Linux.cpp` decodes and encodes PNG
and JPEG through stb_image and stb_image_write (`CMake/FindStb.cmake`, fetched
by CPM), so `Image::decode`, `load`, `encode` and `save` behave as on the other
platforms. `SVG` loses nothing to that: its one renderer on every platform is
`SVGComponent`, and the recorded `Path` is what its path parser builds.
`Apps::showAlert` and the file pickers have no toolkit to draw a dialog with,
so both run zenity (GTK) or, when it is not on `PATH`, kdialog (KDE) as a
child process, waited for on a thread of their own so the loop keeps turning
(`Core/App/Alert-Linux.cpp`, `FilePicker-Linux.cpp`). An alert is zenity's
`--info`, `--warning` or `--error` by its icon, the first button as OK and the
rest as `--extra-button`s (whose label zenity prints, the first button with it
being the answer), or kdialog's message, yes/no or yes/no/cancel box with the
alert's labels, so kdialog shows at most three buttons; neither tool lets the
default button be chosen, Escape or the close box answers unanswered under
zenity, and the child is stopped (SIGTERM) when the app shuts down. With
neither tool an alert is logged and answered unanswered. Under `EACP_HEADLESS=1`, or with neither display server to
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

## Tray icon

`TrayIcon` is an `org.kde.StatusNotifierItem` on the session bus
(`Tray/TrayIcon-Linux.cpp`, `Tray/StatusNotifierItem-Linux.{h,cpp}`), registered
with `org.kde.StatusNotifierWatcher` and again whenever that name gains a new
owner, as when the panel restarts. Each icon opens a connection of its own,
since a host tells items apart by bus name; closing it removes the icon.

Its menu is a second object on that connection, `com.canonical.dbusmenu`
(`Tray/TrayMenu-Linux.{h,cpp}`), which the desktop reads and draws in its own
style. The item names it in its `Menu` property even while it is empty, because
GNOME's AppIndicator extension shows no icon without one and Waybar misses one
named later. Every read and every `AboutToShow` asks the
items for `isEnabled` and `isChecked` again and signals what changed. Item ids
are never used twice, so a late click on a replaced menu gets an error. A left
click runs `setOnClick`'s callback, as on Windows; with a menu and no callback
`ItemIsMenu` is true and the click opens the menu, as on macOS. Shortcuts are
not sent, and responder-selector items are left out.

The D-Bus half is `Graphics/DBus/`. `DBusLibrary-Linux` opens `libdbus-1.so.3`
at run time and declares the functions it calls, so there is no build
dependency; without the library, a session bus or a tray host the icon does
nothing and the app runs on. `SessionBus-Linux` drives a connection from the
event loop: a loop source carries libdbus's watches, and its `prepare`
dispatches whatever is queued before the loop sleeps. `DBusObject-Linux`
answers for an object's properties and introspection, and replies with an error
to whatever it does not know. Handlers run inside libdbus's dispatch, so they
defer application code through `callAsync`.

`Tests/Graphics/TrayIconTests-Linux.cpp` puts messages to both objects with no
bus. On a real desktop, `busctl --user introspect <name> /StatusNotifierItem`
reads a running app's icon back, and `busctl --user call <name> /MenuBar
com.canonical.dbusmenu GetLayout iias -- 0 -1 0` its menu.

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

### H.264 encoding and decoding

`VideoRecorder` and `makeEncoder()` encode with OpenH264, and `makeDecoder()`,
`FrameStream` and `Player` decode with it. Nothing links it: a build needs no
package for it, and on a machine without the library the same binary has
`start()`, `begin()` and `open()` return false and log the reason.

At run time it opens `libopenh264.so.8`, OpenH264 2.6 or a later 2.x, from the
loader's usual places. `EACP_OPENH264_LIBRARY=<path>` names another file, and
then only that one is tried. Fedora installs the library as `openh264`, Debian 13
and later as `libopenh264-8`, and Cisco publishes prebuilt ones; eacp never
downloads one. `VideoTests` lists the tests that need it as skipped where it does
not load. In CI the "Linux WebView" lane, on Debian sid, is the one that installs
it and runs them ([Build.md](Build.md), "Continuous integration").

Decoding is on the CPU, on the thread that asks for the frame. Which streams it
takes is in `Lib/eacp/Video/README.md`, "Decoding on Linux".

A recording is High profile with CABAC, no B-frames, a keyframe at least every
two seconds' worth of frames at the given `fps`, and tagged BT.709 limited
range. Pictures are at least 16x16 and never dropped to hold the bitrate.

Encoding, muxing and file writes run on a thread of the encoder's own, behind a
queue of four pictures and a second of sound. How the queue, dropped pictures
and failures behave is in `Lib/eacp/Video/README.md`, "Encoding on Linux". The
`Screen` and `GpuDirect` capture modes refuse to start on Linux.

### AAC encoding

The sound of a recording is encoded with vo-aacenc, fetched and compiled into
`eacp-video` as a static library, so neither a build nor a machine needs a
package for it.

It encodes AAC-LC at 44.1 or 48 kHz, mono or stereo, at `AudioSpec::bitrate`: 64
kbps per channel by default, clamped to 4 to 160 kbps per channel. The encoder
delays its input by 1600 frames (`aacPrimingFrames`), which
`Mp4AudioTrackSpec::primingFrames` has players skip.

An app that ships `eacp-video` on Linux redistributes vo-aacenc, and Apache-2.0
asks for a copy of its license and notice with it: `COPYING` and `NOTICE` in the
fetched source.

### Camera

`eacp-camera` talks to the kernel's V4L2 interface directly: `linux/videodev2.h`
at build time and ioctls at run time, with no library and no package. MJPEG is
decoded with the stb decoder the image codecs already use. A camera is a
`/dev/video*` node the user may open. Desktop logins usually grant that; elsewhere
the user joins the group that owns the nodes, `video` on most distributions.

- `Camera/V4l2Device-Linux.*`: the nodes, their ids, names and modes, and the
  choice of a mode. Every system call goes through `V4l2::system()`, which
  `Tests/Camera/FakeV4l2-Linux.h` replaces with a fake driver.
- `Camera/V4l2Frames-Linux.*`: the pixel formats and their conversion.
- `Camera/MotionJpeg-Linux.*`: the MJPEG decoder.
- `Camera/Camera-Linux.cpp`: streaming, on a thread of its own.

`CameraTests` opens no real camera unless `EACP_TEST_CAMERA=1` is set, and lists
that test as skipped otherwise. What the backend accepts and how it behaves is in
`Lib/eacp/Camera/README.md`, "Linux".

### WebKit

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
`linuxPreferX11(false)` withdraws the preference before the first window:
the `Gallery` links `eacp-webview`, and its launcher and every demo but the
`Apps/WebView` and `Apps/Mixed` ones (`eacp_add_demo`'s `X11`) withdraw it, so
they stay on Wayland while those demos, each in a child process of its own,
take X11.

### The WPE backend

The WPE backend is WPE WebKit through its 2.0 Platform API, the same
`WebKitEngine` run in process (`InProcessEngine`, `WpeBackend-Linux.cpp`, linking `eacp-wpe` PRIVATE,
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

## Source map

The file-by-file account of the backend: where each piece above lives and how
the halves are joined.

### The window-system seam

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

### The Wayland half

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
nothing on a window with an aspect ratio or a fixed size; `setSize` is ignored
while maximised or full screen, `setFullScreen` takes whichever output the
compositor picks, and a fractional-scale change re-sizes the view surfaces
before `onBackingScaleChanged` fires), a `wl_subsurface`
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
PRIVATE and kept out of the unity batches), and a stub for the system
appearance. The menu bar is drawn in the window ("Menu bar" above):
`Menu/Menu-Linux.cpp` keeps the window half — the bar's view as a second root
bound beside the content (`LinuxWindowSurface::menuBarView`), the content laid
out `contentTop` lower with every app-facing size leaving the bar out, pointer
routing between the two roots, and the shortcuts run from
`LinuxWindowSurface::keyFilter` ahead of the focused view with command as
Ctrl — and `eacp-ui` registers the presenter that draws it
(`UI/Widgets/MenuBarPresenter-Linux.cpp`, kept in every link by
`--undefined=eacpUILinuxMenuBar`).

### The X11 half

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
window once. `SIGPIPE` is ignored while it still has its default disposition,
so a request flushed after the server closed the socket cannot kill the
process; a host's own handler or mask is left alone.
`Window/X11Window-Linux.cpp` is the toplevel:
`WM_PROTOCOLS`/`WM_DELETE_WINDOW`, `_NET_WM_NAME` with `WM_NAME` under it, a
`WM_CLASS` (like the Wayland `app_id`, `WindowOptions::appId`, else the
target's `BUNDLE_ID` from `Platform::getAppId`, else `eacp`), `_NET_WM_PID`,
`WM_NORMAL_HINTS` (minimum size, a fixed size when not resizable, aspect),
`_MOTIF_WM_HINTS` for borderless, a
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
compositor signal.

`Window/X11Input-Linux.cpp` feeds the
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
context and the cursors cached from it and builds both again.

The clipboard is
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
by the thread waiting for it. `TARGETS` is asked first and decides
`hasText`, `hasFiles` and which target to convert, an owner that will not answer
it holds nothing, `getFiles` reads `text/uri-list` back through
`linuxPathsFromUriList` (local `file://` URIs only, the Wayland backend's too), and an `INCR` reply is read chunk by chunk off the `PropertyNotify`s.
Sending `INCR` is not implemented: a selection larger than one request to the
server is refused rather than truncated.

### Embedding: `EmbeddedView` and the root-loop bridge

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
`setBounds` is first called and never after, a geometry the host gives the child
itself is adopted either way, a `ReparentNotify` moves the watch,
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
half.

`Apps/Plugins/X11Host` and `Apps/Plugins/X11Plugin` are the in-tree DAW
stand-in (`Gallery --demo X11Host [--exit-after-ms N]`): a host demo whose window id crosses a four-function C ABI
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
the pair builds wherever `EACP_HAS_GPU` does, the host run as
`Gallery --demo PluginHost` — is the demo: the plugin's
toplevel, its timer and its `callAsync` all run off the host's loop. `X11Host`
now takes both paths at once, since it is an eacp app as well: the plugin
attaches through the bridge and the host registers the same fd through the C
ABI, and `addLoopSource` keeps whichever came last.

### `NativeChildSurface`: a foreign X11 client inside our layout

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

### The Vulkan backend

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
unchanged beside it. `GPUView::setRenderScale` builds that swapchain smaller
than the view where `ViewSurface::stretchesBuffer` says the window system
stretches it back (Android, Wayland with `wp_viewporter`) and is a no-op on
X11; Metal and D3D12 honour it too (`Lib/eacp/GPU/README.md`, "Rendering
fewer pixels than the view covers"). The GPU module knows the window system only as the
`NativeSurfaceHandle` it branches on in `createSurface()` and neither links
nor includes it. Under `EACP_HEADLESS=1`, with neither `WAYLAND_DISPLAY` nor
`DISPLAY` to reach, or when the preferred backend cannot connect, a window is
built with no surface, exactly the headless backend this grew out of.
The floor is Vulkan 1.1 with timeline semaphores, dynamic rendering or
renderpass2 with depth-stencil resolve, and format-less storage image writes,
each probed on its own so a refused device is logged with exactly what it
lacks. `VK_KHR_synchronization2` is used where present; without it (or under
`EACP_VK_LEGACY_SYNC=1`) the `vkCmdPipelineBarrier2`, `vkCmdWriteTimestamp2`
and `vkQueueSubmit2` every call site uses are eacp's own
(`Vulkan/VulkanLegacySync-Linux.cpp`), translating the flags by table. Partially
bound descriptors are not used at all: every slot a pipeline uses is written at
each bind, with a zeroed placeholder (`Vulkan/VulkanPlaceholders-Linux.cpp`)
where nothing was bound. A Galaxy A40 (Mali-G71, Vulkan 1.1, Android 11), which
has neither extension, runs HelloGPU on that path. Device loss is terminal (no
`VkDevice` rebuild; `onDeviceRestored` never fires).

### The text half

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

### What stays absent

What stays absent is `EACP_HAS_CONTEXT`: no 2D `Context`, so `Font`,
`TextMetrics`, `TextInput` and the retained layer classes are
left out of the Linux source list rather than stubbed, and with them
`Apps/Graphics` and the `Apps/GPU` examples that paint a 2D overlay. `EACP_HAS_CONTEXT` is also a PUBLIC compile definition on
`eacp-graphics`, and the `Graphics.h` umbrella leaves those headers out
where it is 0. `Path` is there as recorded geometry only
(`Primitives/Path-Linux.{h,cpp}`, Android's too), which is what
`SVGPathParser` builds into. Every GPU test but the Metal-only
`TextureInteropTests.mm` runs there on lavapipe.

## Running the window and present tests

The `Dockerfile` reproduces all four steps of the CI Linux lanes (`ci-build`
passes `-LE webview-x11` as the plain test step does); the commands are in
[Build.md](Build.md), "Continuous integration". The Weston and Xvfb steps are
how the window and present tests run for real, one window system each:
`Scripts/with-weston` (also `with-weston` in the image)
wraps a command in a headless Weston session (the GL renderer where a
`/dev/dri/renderD*` node exists, the no-op one otherwise or if GL fails;
`EACP_WESTON_RENDERER=gl|noop` forces one), which is where
`WaylandWindowTests` and `GPUTests`' `Present` cases run, and
`Scripts/with-xvfb` (`with-xvfb`) wraps one in an Xvfb with no window manager
at all — the harshest thing a toplevel meets — exporting
`EACP_WINDOW_SYSTEM=x11` and `EACP_XVFB_OUTPUT`, which is where
`X11WindowTests` (52 cases over two sources, its own `main` defaulting the
same override so the binary run by hand on a desktop still tests X11; the 9
`X11/clipboard` ones in `X11ClipboardTests-Linux.cpp` drive a second xcb
connection as another client, on a thread of its own where it has to own the
selection while eacp blocks reading it), `EmbeddedViewTests` (17, the
same default), `NativeChildSurfaceTests` (22, the same default) and the same `Present` cases run over `VK_KHR_xcb_surface`. Only
the X11 suites are filtered in and out; everything else already ran under
Weston. `with-xvfb` sets `MESA_VK_WSI_DEBUG=sw`, since Xvfb has no DRI3 and a
hardware Vulkan driver presents to an X server only through it; lavapipe
presents through shared memory either way (see "Dependencies" above).
`EACP_REQUIRE_DISPLAY=1` makes those tests fail rather than self-skip
without a display server, as
`EACP_REQUIRE_FONTS=1` does for the font tests. `with-weston` gives its
session a seat with a keyboard, so a mapped toplevel takes keyboard focus and
the four `Wayland/clipboard…` cases, whose `set_selection` needs the serial
that focus brings, run rather than skip: Weston 15 and later through the
headless backend's `--fake-seat`; an older Weston, where no render node needs
the GL renderer's dmabuf, through its X11 backend in a private Xvfb (the
pixman renderer), whose seat it forwards; an older one with a render node keeps
the seatless headless backend, and those cases skip.
`EACP_WESTON_SEAT=fake|x11|none` forces one; an X11 seat that will not come up
(no Xvfb, no X11 backend in the package) falls back to the seatless one.
Nothing drives that seat, so Xvfb
is still the first place input is exercised on any lane: 19 of the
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
of the suite runs at whatever scale that session named.

A display has one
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

## Building without it

`-DEACP_BUILD_GRAPHICS=OFF` builds the portable half on Linux as on any other
platform — `Core`, `Network`, the shader EDSL and emitters, the CPU
compute interpreter, the ML graph builder — and is the only switch that turns
the graphics modules off; there is no Linux-specific one. How CI builds and
tests the backend, and the Docker commands that reproduce its four steps, are
in [Build.md](Build.md); "Running the window and present tests" above is what
those steps run.

## Environment variables

| Variable | What it does |
| --- | --- |
| `EACP_WINDOW_SYSTEM=wayland\|x11` | Overrides the backend a window gets. Otherwise a plugin copy, and an app linking the GTK `WebView`, takes X11, and any other standalone app takes Wayland when a compositor answers, X11 when none does |
| `EACP_WEBKIT_HELPER=<path>` | The `eacp-webkit-helper` the GTK `WebView` starts, instead of the one beside the module or in the build tree |
| `WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1` | WebKit's own: turns off its bubblewrap sandbox, which cannot start in an unprivileged container. For tests only |
| `EACP_HEADLESS=1` | Builds every window with no surface and never shows it; the GPU tests still run on lavapipe with no display server |
| `EACP_VK_SOFTWARE=1` | Prefers a CPU Vulkan device (Mesa's lavapipe), mirroring `EACP_D3D12_WARP` |
| `EACP_GPU_POWER=default\|low\|high` | Which GPU the Vulkan device takes: the first usable one in the loader's order (the display GPU), an integrated one first, or a discrete one first. Overrides `GPU::setPowerPreference` |
| `EACP_VK_VALIDATION=1` | Enables `VK_LAYER_KHRONOS_validation` with a debug-utils messenger that logs |
| `EACP_VK_RENDER_PASSES=1` | Runs a Vulkan 1.3 device on the render-pass path a 1.1 device takes |
| `EACP_VK_LEGACY_SYNC=1` | Runs a device with `VK_KHR_synchronization2` on the Vulkan 1.0 barrier and submit path a device without it takes |
| `EACP_OPENH264_LIBRARY=<path>` | The OpenH264 library the H.264 encoder and decoder open, instead of the system's `libopenh264.so.8` |
| `EACP_TEST_CAMERA=1` | Lets `CameraTests` stream from the machine's first camera for a few seconds, printing frame counts and brightness and keeping no picture |
| `EACP_X11_NO_XI2=1` | Refuses XInput 2, so the X11 backend takes the core pointer path |
| `EACP_REQUIRE_GPU=1` | Makes `GPUTests` fail rather than self-skip when no device came up |
| `EACP_REQUIRE_DISPLAY=1` | Makes the window and present tests fail rather than self-skip without a display server |
| `EACP_REQUIRE_FONTS=1` | Makes the font tests fail rather than self-skip when fontconfig resolves nothing |
