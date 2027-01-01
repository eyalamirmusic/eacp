# Architecture

The module-by-module account of eacp's libraries: what each piece of `Core`
(app lifecycle, shutdown, alerts, threads, network, processes, files, zip),
`Graphics` and the GPU-adjacent modules does, how it behaves on each platform,
and which tests cover it. `Docs/Toolbox.md` is the shorter reuse map — read it
before writing a helper — and the module READMEs (`Lib/eacp/GPU/README.md`,
`Lib/eacp/UI/README.md`, `Lib/eacp/ML/README.md`) hold the in-depth accounts
of their modules.

New source files are added directly to the module's CMakeLists.txt under the
appropriate `target_sources(...)` call. Platform-specific sources go inside the
matching `APPLE`/`IOS`/`WIN32`/`LINUX` branch.

## Core Library (`Lib/eacp/Core`)

### App/ - Application lifecycle management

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
  next, and first in `detachCurrentThreadAsMain`. Where the root loop never
  returns (the web, and a headless app on iOS, whose `UIApplicationMain` holds
  the process) the root loop's `quit()` runs the same steps,
  `Detail::finishRootLoop()`, and exits with the return value; `stopEventLoop`
  there still ends only a nested pump. The pass runs on the main thread,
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
  (`Utils/Console.h`), plain stdout/stderr lines where `LOG` timestamps.
  `runConsole` hides the macOS Dock icon as the body starts, and prints an
  escaping `std::exception` as `<program>: <what()>` and exits 1.
  `runTool(argc, argv, body)` and `runTool(body)` do the same with no event
  loop: the body runs directly on the calling thread, which must be `main()`'s,
  and the same shutdown steps follow it. On macOS that skips starting
  `NSApplication`, most of a short tool's run time. Use `runTool` for a tool
  that computes, reads and writes files or runs processes, and `runConsole` for
  one that needs the loop running: windows, alerts, `NSApplication`, or COM
  set up by the loop on Windows. Under `runTool`, work given to `callAsync`,
  `callAfter` or a `Timer`, and what is delivered through them
  (`Processes::runAsync`, a pool task's `onMainThread`), runs only while the
  body pumps with `EventLoop::runFor` or `runEventLoopUntil`; what is left when
  the body returns is dropped. `quit(n)` ends such a pump but not the body,
  whose return value is the exit code; `return getReturnValue()` passes `n` on.
  On the web a body can pump only where `canWaitForEventLoop()` is true. A parser
  binds variables the caller already has; their values when `parse()` first
  runs are the defaults the help shows:

  ```cpp
  auto cli = Args::Parser {"Scanner", "Describes every plugin."};
  cli.option("--output", "-o", options.cachePath, "the database to write");
  cli.option("--jobs", options.jobs, "parallel workers").atLeast(1);
  cli.flag("--force", options.force, "rescan everything");
  cli.positional(bundles, "bundle");

  if (auto code = cli.exitCodeFor(cli.parse()))
      return *code;
  ```

  It accepts `--name value`, `--name=value`, `-o value`, `-h`/`--help` and
  `--` (everything after it positional). A value is the next argument unless
  that is a declared option, so `--offset -5` works. `attached()` lets an
  option's single-dash names take the value with no space: `-I` accepts `-Idir`
  and `-I dir`, and `-D` reads `-DX=1` as `X=1`. A name declared with a final
  `=`, such as `-std=`, takes only `-std=c17`. An exact name wins over an
  attached value, then the longest attached name. A Vector option repeats, the
  first occurrence replacing its default (`unique()` skips repeats); a
  `std::optional` is set only when a value is given. Integer bounds
  (`atLeast`/`atMost`) are checked at full width before narrowing, so a
  `uint16_t` port with `atMost(1024)` reports `--port must be at most 1024,
  not '70000'`. `fromEnv(name)` reads a variable the command line overrides;
  `negated()` makes a flag store false; `choices()` match in any case; `fail()`
  reports a post-parse problem as `exitCodeFor` does (exit code
  `Args::badArguments`, 2). `parse(argc, argv)` reads through
  `utf8Arguments`, which on Windows recovers characters the ANSI code page
  lacks from the process's wide command line.
- Quitting: `quit()` is unconditional. On macOS, Cmd+Q, the app menu's Quit,
  Dock ▸ Quit and a quit Apple Event go to `requestQuit()`
  (`App/AppEvents.h`), which asks
  `setQuitHandler`'s handler (return false to stay running, e.g. a tray app
  hiding its window) unless `isSystemPoweringOff()` says a logout, restart or
  shutdown has been announced. An app with its own `NSApplicationDelegate`
  calls `requestQuit()` from `applicationShouldTerminate:` and replies
  `NSTerminateCancel`. The app is destroyed by `run<T>()` once the loop has
  unwound, never from inside a loop callback. In a dynamic library, `run<T>()`
  schedules the app onto the host's loop and returns at once
  (`isRunningAsPlugin()`); its `quit()` stops the process root loop when an
  eacp host runs it, and does nothing under a foreign host.
- Dock, badge and lifecycle hooks (`App/AppShell.h`; the reopen and suspend
  handlers in `App/AppEvents.h`): `setDockIconVisible(false)`
  makes a menu-bar/tray-only app on macOS (set `LSUIElement` in Info.plist for
  a flicker-free launch). `setAppBadge(text)` draws on the macOS Dock tile, and
  on Windows becomes a taskbar overlay icon at the small-icon size (two or
  three characters fit) on the process's first visible top-level window.
  `setReopenHandler` (macOS) runs when the Dock icon is clicked with no window
  visible, e.g. to show a window hidden by `WindowOptions::hidesOnClose`.
  `setSuspendHandler` (iOS and Android) is called with true when the app goes
  to the background, and false when it returns. `isDistributionSigned()` is
  true for a Developer ID or Apple-issued signature on macOS, an embedded
  Authenticode signature on Windows, and no development provisioning profile
  on iOS; expiry and revocation are not checked, so the answer is stable
  offline.
- Quitting with the parent (`App/AppEvents.h`): on Windows a build for which
  `isDistributionSigned()` is false quits when the process that started it
  exits, so that stopping a run in an IDE also stops the app. A long-running
  app, e.g. a tray app, calls `setQuitsWithParent(false)` before `run<T>()` or
  in its constructor to keep running. No other platform does this, and the
  call has no effect there.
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
  (retried on later turns while nothing can present it). Desktop Linux runs
  the file pickers' tools as a child process waited for on a thread of its
  own (`Alert-Linux.cpp`): zenity's `--info`/`--warning`/`--error` with the
  first button as OK and the rest as extra buttons, else kdialog's
  message/yes-no/yes-no-cancel boxes for up to three (laid out as
  `planMessageBox` lays out `MessageBoxW`), each stopped at shutdown; neither
  lets the default button be chosen. Android (`Alert-Android.cpp`) builds an
  `AlertDialog` over `Jni::activity` on a thread of its own running a
  `Looper`, since a NativeActivity has no Java code to run on the UI thread or
  to implement a listener: each button and the dismissal get a `Message`
  whose callback is a `FutureTask`, which a second thread polls, quitting the
  `Looper` once the dialog is dismissed; positive, negative and neutral are
  the first button, the cancel button and the rest
  (`Detail::planAndroidDialog`), more than three a single-choice list under
  the platform's OK and Cancel; the dialog is dismissed at shutdown and given
  up unanswered when its activity goes. The web (`Alert-Web.cpp`) puts a
  `<dialog>` in the page with `showModal()` rather than `window.confirm`,
  which would block the loop's one thread and offers two fixed buttons: the
  default button has the focus, Escape is the cancel button or nothing, and
  the dialogs are removed at shutdown. Nobody choosing — a
  quit, a failed or dismissed dialog, an answer dropped unanswered (the last
  copy of the answer going answers it), headless, nothing to show it with
  (Linux without zenity or kdialog, Android without an activity, the web under
  node), a standalone app with no loop running (answered at once on
  the calling thread; `isEventLoopRunning` answers for the whole process) —
  answers `Detail::unansweredButton`: the cancel button, else the default.
  The platforms' id-to-button mappings are `Detail::` functions in
  `Alert.cpp` so every lane tests them. `setAlertPresenter` replaces the
  dialog (and the headless answer) at each alert's turn, which is how
  `Tests/Core/AlertTests.cpp` and an app's own tests see and answer alerts;
  replacing it answers the alert the old one held as unanswered.
  `Apps/UI/AlertDemo` (component tier, so every platform builds it) is the
  hand check of the native dialogs.
- File choosers (`App/FilePicker.h`): `chooseFile`/`chooseFiles`,
  `chooseSaveFile` and `chooseDirectory`, blocking, and each with an `Async` form answering on
  the main thread exactly once. Each platform implements only the multi-file
  `chooseFiles`/`chooseFilesAsync`; `chooseFile` and `chooseFileAsync` are
  them with `allowMultiple` off, taking the first path (`App/FilePicker.cpp`).
  macOS is `NSOpenPanel`/`NSSavePanel` (`allowsMultipleSelection`), the async
  forms modeless; Windows `IFileOpenDialog` (`FOS_ALLOWMULTISELECT`,
  `GetResults`) and `IFileSaveDialog` behind the `FilePicker-Windows.h`
  seams, the async forms the blocking ones run from the loop; desktop Linux
  zenity (`--multiple --separator=<newline>`) or kdialog (`--multiple
  --separate-output`) as above. iOS has no blocking chooser: `chooseFilesAsync`
  is a `UIDocumentPickerViewController` opened `asCopy` for the content types
  the extensions name (`FilePicker-Apple.h`, shared with macOS; `public.item`
  when there are none), so the paths are copies in the app's temporary folder,
  readable with no security scope held; the save and folder choosers answer
  `nullopt`. Android and the web answer `nullopt`/nothing. Pickers on iOS are
  presented from `Detail::presentingController()` (`Presenting-iOS.h`, which
  alerts, the share sheet and `Files::openWithSystem` use too) and answered
  through `EACPPickerAnswer`, the delegate that also answers a sheet swiped
  away. `chooseMediaAsync(MediaPickerOptions)`
  picks images and/or videos: on iOS a `PHPickerViewController` (no
  photo-library permission), each item's file representation (the library's
  own format, `PHPickerConfigurationAssetRepresentationModeCurrent`) copied
  into a folder of its own under the temporary folder and the answer given in
  pick order once all are copied (`MediaPicker-iOS.mm`); everywhere else
  `chooseFilesAsync` filtered to `Detail::mediaFileOptions`' extensions
  (`MediaPicker-Default.cpp`). `Apps/UI/FilePickerDemo` is the hand check.
  `title` and `initialDirectory` apply on macOS and Linux (home folder when
  empty); Windows ignores them, and iOS uses only `initialDirectory`.
- Clipboard (`App/Clipboard.h`): `getText`/`getFiles` read the system
  clipboard on every call; `hasText`/`hasFiles` ask without fetching the
  payload, e.g. to enable a Paste item. On Linux the windowing backend
  installs the clipboard (`Clipboard-Linux.h`); with none, reads are empty.
  The web reads a mirror of what the program copied and what the page saw
  pasted or copied.
- Keeping the screen awake: `KeepScreenAwake` (`App/ScreenAwake.h`), a
  movable RAII holder made and dropped from any thread. `ScreenAwake.cpp`
  counts the holders of this eacp copy under a mutex and, on the main thread
  (at once there, else through `callAsync`), tells the platform only when
  "any holder alive" changes: `Detail::setPlatformScreenAwake`. macOS takes an
  IOKit `PreventUserIdleDisplaySleep` assertion (`ScreenAwake-macOS.cpp`, so
  `eacp-core` links IOKit), iOS sets `idleTimerDisabled`, Windows calls
  `SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED |
  ES_SYSTEM_REQUIRED)`, a state that belongs to the main thread, Android puts
  `AWINDOW_FLAG_KEEP_SCREEN_ON` on the activity through
  `ANativeActivity_setWindowFlags`, which hands it to the UI thread
  (`Window-Android.cpp` sets the activity with `setScreenAwakeActivity`, so a
  recreated activity gets it again), and the web holds a Screen Wake Lock
  (`ScreenAwake-Web.js`, proxied to the browser's main thread), asked for again
  on every `visibilitychange` to visible while it is wanted, since the browser
  drops it with the page hidden. Desktop Linux is `ScreenAwake-Default.cpp`:
  nothing held, `canKeepScreenAwake()` false. `Tests/Core/ScreenAwakeTests.cpp`
  counts holders on every lane; `ScreenAwakeTests-macOS.cpp` reads the
  assertion back from the power manager. `Apps/UI/ScreenAwakeDemo` is the hand
  check.
- Haptics: `Haptics::impact`/`selection`/`notify`/`transient`/`play`
  (`App/Haptics.h`) return at once from any thread and play on the main
  thread, before returning when called there, with nothing to wait for;
  `prepare()` warms the hardware ahead of a tap and `isAvailable()` answers at
  run time. iOS (`Haptics-iOS.mm`) keeps one `UIImpactFeedbackGenerator` per
  style, a `UISelectionFeedbackGenerator` and a
  `UINotificationFeedbackGenerator`, made on the first tap, and plays a
  transient through a `CHHapticEngine` (auto shutdown, restarted after a stop
  or a server reset), falling back to the nearest impact
  (`Detail::impactForTransient`) where it cannot; `isAvailable` is Core
  Haptics' `supportsHaptics`, false on an iPad and in the simulator. No
  Info.plist key or entitlement is needed. macOS (`Haptics-macOS.mm`) plays
  each tap as one of `NSHapticFeedbackManager`'s three patterns
  (`Detail::macPatternFor`), felt only through a Force Touch trackpad with a
  finger on it; AppKit cannot say whether one is there, so `isAvailable` is
  true. Windows, Linux, Android and the web compile `Haptics-Default.cpp`,
  which is unavailable and plays nothing. `setPlayer` stands in for the
  platform, which is how `Tests/Core/HapticsTests.cpp` sees each tap; the
  mappings are `Detail::` functions in `Haptics.cpp` so every lane tests them.
  `Apps/UI/HapticsDemo` is the hand check on a device.

### Graphics/ - Rendering and UI

- `Context`: Abstract base for drawing operations, backed by Core Graphics on
  Apple platforms and Direct2D on Windows; absent on Linux, Android and the web
  (`EACP_HAS_CONTEXT`)
- `View`: UI component base class with `paint(Context&)` and `mouseDown(MouseEvent)` virtual methods.
  A `keyDown`/`keyUp` override keeps every key it is handed unless it calls
  `passKeyOn()` (`dispatchKeyEvent` returns which); on Android a passed-on
  `KeyCode::Back` — its own code, not `Escape` — leaves the activity, so a view
  closes a popup on Back and passes every other press on. Keys go to the view
  that last called `focus()` (the content view when none has) and up its
  parents while each passes them on: AppKit's first responder on Apple, and on
  Windows, Linux, Android and the web one record on the root view that the window's
  `dispatchKeyEvent` reads, dropped when the focused view leaves the tree.
  A view that learns only later that a key it kept was not its own hands it to
  its parents with `passKeyToParents`.
  Files dragged in from the OS reach a view that called `setAcceptsFileDrops()`
  through `fileDragEnter`/`fileDragMove` (whose answer picks the copy or the
  refusal cursor), then `filesDropped` or `fileDragExit`, on macOS, Windows, iOS
  and the web (not Linux). On iOS (`View/FileDrop-iOS.h`) a drag carries data,
  not paths, so enter and move get the paths the items will be saved under, in
  a fresh directory under the app's temporary directory per drag, named from
  each item's suggested name and type; on the drop each item is copied there and
  `filesDropped` runs on the main thread once all have arrived, with those that
  did (a drop where all failed is a `fileDragExit`). The files are the app's to
  move or delete. A link or text selection with no suggested name is not
  offered. The web works the same way with stand-in names (`Docs/Web.md`,
  "Files").
  `showEditMenu(EditMenu)` opens iOS's menu of Cut, Copy, Paste and Select All
  over a focused view (`View/EditMenu-iOS.mm`: `UIEditMenuInteraction`, or
  `UIMenuController` on iOS 15) and reports the item picked to `onAction`;
  elsewhere nothing is drawn. `TextEditor` opens it by itself
  (`Lib/eacp/UI/README.md`, "Edit menu")
- `Window`: the platform window (Cocoa, Win32, UIKit, Wayland or X11, Android's
  `ANativeWindow`, or a `<canvas>` on the web) with configurable flags.
  `WindowOptions` is an aggregate built with designated initializers
  (`{.title = "Demo", .width = 720, .height = 520}`).
  - Size: every size the window takes (the first one, a drag, maximise, zoom,
    full screen, a display too small for it, `setSize`) goes through
    `onWillResize`, then `sizeConstraint`, then `aspectRatio`, so the window
    never holds a shape the rule forbids. `AspectRatioLock {{16, 9},
    {.top = 56}}` locks the content below a 56-point header to 16:9, and
    the same lock's `lockedArea(bounds)` is where the view lays that content
    out.
    Full screen and maximise give a constrained window the largest size the
    rule allows, centred: macOS and the Wayland compositor letterbox the rest
    in black, Windows leaves the desktop. Wayland cannot letterbox a maximise,
    so there `toggleMaximize` does nothing for a window with `aspectRatio` set
    or that does not resize, and a compositor-started maximise is refused when
    the rule would change its size.
  - Full screen: `allowsFullScreen` (macOS) covers the green button, the
    Window menu and ctrl-cmd-F; with `aspectRatio` set it defaults to off and
    the green button zooms. `setFullScreen` uses macOS's own Space, the
    Wayland compositor's or the X11 window manager's full screen, and on
    Windows lays a frameless window over the whole monitor. Where nothing
    grants it (no X11 window manager, `allowsFullScreen` off) the window stays
    a window; iOS and Android always fill the screen.
  - Position: `getPosition`, `setPosition`, `initialPosition` and
    `events.onMoved` share one space, screen points from the primary
    display's top-left growing right and down, so a position saved on quit can
    be handed to `initialPosition` on the next launch, which keeps it on the
    display.
  - `hidesOnClose`: closing hides the window and fires `events.onHidden`
    instead of `onQuit`, the place for a tray-resident app to drop its Dock
    icon; bring it back with `setVisible(true)` from a tray icon, a Dock
    reopen (`Apps::setReopenHandler`) or a notification.
  - Icons: `applicationIcon` changes the running app's icon (Windows: title
    bar, taskbar, Alt-Tab; macOS: the Dock tile). Finder, Explorer and a Dock
    tile of an app not yet running show the static icon from
    `eacp_set_app_icon`.
- Menus (`Menu/Menu.h`): `setApplicationMenuBar(bar, window)`. A macOS menu
  bar belongs to the application, so the window is ignored there; on Windows
  and Linux the bar belongs to the window, and an app with several calls it
  per window. On Windows and Linux the bar adds to the window: the content
  keeps its size, laid out below the bar, and `Window::getSize`, `onResize`
  and the size constraint leave the bar out. Linux draws the bar itself and
  needs `eacp-ui` linked (without it the shortcuts still work and no bar
  shows; `Docs/Linux.md`, "Menu bar"); iOS and Android ignore it. `isEnabled`
  and `isChecked` are asked each time a menu is about to show, so items follow
  live state; a null `isChecked` means the item is not checkable at all, not
  unchecked. A responder-selector item (`withResponderSelector`, "copy:")
  sends its selector to the focused view on macOS, which enables it, and is
  left out elsewhere. `standardApplicationMenu` is the macOS application menu
  (About, Hide, Quit), on Linux "File" holding Quit (Ctrl+Q), to which an app
  adds its own File items, and on Windows an empty menu the bar leaves out.
  `standardEditMenu` is required for a WebView on macOS to get Cmd+X/C/V/A,
  which macOS delivers only by matching the menu bar. Off Apple the shortcuts
  print and match `command` as Ctrl, with the Windows/Super key up; a
  Win32 accelerator label is only drawn, the key itself is matched by
  `findShortcutItem` (`Menu/MenuCommands.h`).
- Tray icons (`Tray/TrayIcon.h`): a status item in the macOS menu bar, the
  Windows notification area or the Linux desktop's tray
  ([Linux.md](Linux.md), "Tray icon"), removed when the `TrayIcon` is
  destroyed; a no-op on iOS, Android, the web and in headless mode. It needs
  no `Window`: with
  `Apps::setDockIconVisible(false)` it makes a tray-only app with no Dock icon
  or taskbar button (`TrayApp` example).
- System chrome (`Window/SystemChrome.h`): `Window::setStatusBar`,
  `setHomeIndicatorAutoHidden`, `setSystemGestureDeferredEdges`,
  `setSupportedOrientations` and `lockOrientationToCurrent`, each starting from
  its `WindowOptions` field. `Window.cpp` keeps the value on every platform and
  hands it to `systemChromeChanged`. On iOS (`Window-iOS.mm`) the root
  `WindowViewController` answers `prefersStatusBarHidden`,
  `preferredStatusBarStyle`, `prefersHomeIndicatorAutoHidden`,
  `preferredScreenEdgesDeferringSystemGestures` and
  `supportedInterfaceOrientations` from it, and each change calls the matching
  `setNeeds…Update`. An orientation change also calls
  `setNeedsUpdateOfSupportedInterfaceOrientations` and
  `requestGeometryUpdateWithPreferences:` on iOS 16 and later, and
  `attemptRotationToDeviceOrientation` on iOS 15. The mask asked for is the
  overlap with the Info.plist's `UISupportedInterfaceOrientations` (`~ipad` on
  an iPad), or the plist's own set where there is none, since UIKit raises an
  exception on a mask with no overlap (`InterfaceOrientations::within`;
  UIKit's names are in `SystemChrome-iOS.h`). The bundle template sets no
  `UIViewControllerBasedStatusBarAppearance`, so it defaults to YES, which
  per-controller status bars need. An app that sets it to NO loses the status
  bar calls. An iPad app that can share the screen is rotated by the user
  whatever it asks, so `getSystemChromeSupport().orientationLock` is false
  there unless the plist has `UIRequiresFullScreen`
  (`eacp_add_plist_entries(<app> UIRequiresFullScreen TRUE)`). Every other
  platform builds `SystemChrome-Default.cpp`: the values are kept, nothing
  changes on screen, `getSystemChromeSupport()` is all false and
  `getInterfaceOrientation()` is empty. Android's immersive mode and
  `setRequestedOrientation` are not wired yet. `Tests/Graphics/SystemChromeTests`
  covers the values on every lane, `SystemChromeTests-iOS.mm` covers the UIKit
  masks and the view controller's answers, and `Apps/UI/SystemChromeDemo` is
  the hand check.
- System text size (`Helpers/SystemTextSize.h`): `getSystemTextFonts()` gives
  the point size and CSS weight of each iOS text style (`body`, `headline`,
  `caption1`, …) at the user's Dynamic Type setting, the accessibility sizes
  included, and `SystemTextSizeObserver` calls back when they change. Every
  other platform returns the sizes of iOS's default setting and never calls
  back.
- `Path`: Vector path drawing (rect, ellipse, curves)
- `Font`: CoreText / DirectWrite typography, `EACP_HAS_CONTEXT` only
- `Primitives.h`: Basic types (`Point`, `Rect`, `Color`)
- `Image/Image`: a decoded raster, `width * height * 4` bytes of 8-bit RGBA,
  no row padding, top-left origin, straight alpha. Copies share one
  ref-counted buffer, so an `Image` passes like a handle; `set()` and
  `prepareForOverwrite()` on a shared one detach it first, and reads never do.
  `decode()`/`load()` read PNG or JPEG through the platform codec (ImageIO on
  Apple, WIC on Windows, `BitmapFactory` on Android, stb on Linux and the web)
  and fail by returning an invalid image; the constructors throw
  `std::invalid_argument` on a bad size and `encode()`/`save()` throw
  `std::runtime_error`. Decoding turns a photo upright by its EXIF Orientation
  (an iPhone portrait photo is stored sideways, tagged `rotate90`);
  `ImageDecodeOptions::applyOrientation = false` keeps the stored pixels, and
  `ImageOrientation.h` has the pieces for doing it by hand.
  `ImageDecodeOptions::rawData` decodes through stb on every platform with no
  colour management (embedded profiles, gAMA, cHRM and sRGB are ignored) and
  no premultiplied round trip, so normal or metallic-roughness maps keep the
  colour under alpha 0; 16-bit PNG channels keep their high byte.
  `Image::readSize()` reads the size a full decode would have from the header
  alone, and `ImageDecodeOptions::minimumSize` decodes to a reduced size
  ("Decoding to a reduced size", below).
  `prepareForOverwrite()` hands a per-frame writer (a SIMD kernel, a camera
  colour convert) the buffer without zero-filling it, reallocating only on a
  size change or when shared; `ImageOps`' `Image&` overloads and
  `CameraFrame::toImage(Image&)` use it. `pixelBuffer()` (weak, so it neither
  keeps pixels alive nor forces a detach) and `pixelGeneration()` together
  name the exact pixels for a cache without reading them
- `Image/ImageOps`: `resizeBilinear` and `warpAffineInverse` reproduce OpenCV's
  `cv::resize` `INTER_LINEAR` (half-pixel centres) and `cv::warpAffine`
  `INTER_LINEAR | WARP_INVERSE_MAP` with `BORDER_REPLICATE`, so ML
  preprocessing validated against OpenCV can drop it. `mirroredCrop` is a
  selfie-view crop in one pass. Texel packing (`packRgba8`, red in the low
  byte) and premultiplied BGRA readback (`imageFromPremultipliedBgra`, what
  D3D, Metal, Vulkan and WPE read back) live here too
- `Image/ClipboardImage`: the image half of `Clipboard`, uncached like the
  text. macOS and iOS write PNG and read whatever ImageIO decodes; Windows
  writes PNG and `CF_DIBV5` and reads either or any `CF_DIB`. Linux, Android
  and the web have none (`hasImage` false, `getImage` empty). `hasImage` never
  shows iOS's paste banner; `getImage` does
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
  `BTN_TRIGGER` rather than `BTN_GAMEPAD` are not taken. On the web
  (`GameInput-Web.cpp`) gamepads come from the browser's Gamepad API, polled
  every animation frame on the one thread and mapped from the W3C standard
  layout; a pad without the standard mapping is not taken (`Docs/Web.md`,
  "Windows, views and input"). Android has no feed yet.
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
  `Tests/Graphics/GameInputTests-Web.cpp` (8 cases) checks the standard
  mapping, that no other mapping is taken, and the family from `Gamepad.id`
  as Chrome, Firefox and Safari write it, and drives a stand-in
  `navigator.getGamepads()` through the whole web backend under node.
  `Apps/UI/GamepadDemo` is the controller tester: a disc the sticks move and aim, each of the fifteen buttons doing a
  visible thing and announcing its press and release in a log, and a panel of
  every button and axis named as the pad's `GamepadFamily` prints them.
  Usage, once per frame in `update()`:

  ```cpp
  auto& frame = input.snapshot();
  if (frame.isDown(KeyCode::W)) ...
  if (frame.wasPressed(KeyCode::Space)) ...
  yaw -= frame.mouseDelta().x * sensitivity;
  for (auto& pad: frame.gamepads()) walk(pad.leftStick());
  ```

  Losing key focus releases every key and button. `GameInputQueue` producers
  ignore a press of a held key and a release of an unheld one; connecting a
  gamepad already connected updates its family and player index, and
  disconnecting releases its buttons and zeroes its axes first. Gamepad axes
  are state, not events: a frame gets the latest value of each. Keys or
  buttons left in the wrong state by racing producers are corrected with a
  synthesized event stamped at the snapshot, an edge like any other; movement
  that did not fit the ring still reaches `mouseDelta()`.
- `Window/EmbeddedView`: a surface of ours inside a native view a host owns:
  an `NSView*` on macOS, a `UIView*` on iOS, an `HWND` on Windows, an X11
  window id on Linux. A host that hands over its whole window says nothing
  more: the surface fills it and follows its size (`setSize` resizes it by
  hand). A host with a layout of its own calls `setBounds` (points, y-down
  from the host's top-left, converted and rounded outwards to pixels), and
  from then on places the surface itself whenever its layout moves.
  `setVisible` hides the surface itself; `View::setVisible` on the content
  only hides what it draws, and on Windows leaves a child window taking the
  mouse. `setPixelsPerPoint` is for a host that scales its own window, whose
  scale the display does not report. `EmbeddedView-iOS.mm` is the macOS one in UIKit (a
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
  pixels needs. The handle is what VST3's `IPlugView::attached()` takes for
  `kPlatformTypeNSView`, `kPlatformTypeHWND` or
  `kPlatformTypeX11EmbedWindowID`; it is not `View::getHandle()`, which on
  Windows is a composition visual nothing can be parented into. On Windows
  and Linux it exists once the view is in a `Window` or `EmbeddedView`, so
  ask from an editor's `onAttached()`. The Windows `HWND` is remade under the
  current window after the one holding it is destroyed; the Linux id lasts
  the surface's life. A Windows child is placed in its top-level window's
  coordinates, so a container that moves children without resizing them
  calls `refreshPlacement()`. Destroying the surface destroys only the
  container: detach the foreign content first (VST3's `removed()`). The
  Linux one is described in `Docs/Linux.md`, "Source map"
- `Window/KeyForwarding`, `KeyGrab`: `EmbedderKeyForwarder` sends the keys a
  hosted editor leaves unhandled back to the host's main window; on macOS it
  briefly makes that window key and dispatches through `NSApp` so a DAW's
  shortcut hooks and menu equivalents see them

#### Decoding to a reduced size

```cpp
auto natural = Image::readSize(bytes);
auto image = Image::decode(bytes, {.minimumSize = {48, 47}});
// image is exactly coveringImageSize(natural, {48, 47}): 49x47 for 1890x1843
```

The result covers the minimum on both sides, keeps the aspect ratio and is
never larger than the image. The side that decides the scale comes out as
asked and the other is rounded up, so neither reaches 0; a side of 0 in the
minimum asks for nothing. Both sizes are the upright ones, or the stored ones
with `applyOrientation = false`. Pixels are averaged by area, weighted by alpha
(each channel on its own with `rawData`), with the colour handling of a full
decode. Any thread may call either.

How much is held at once depends on the platform's codec:

| Platform | Decoded pixels held |
| --- | --- |
| Apple, opaque, at most half size | an ImageIO thumbnail of about twice the target |
| Apple, translucent or above half size | the full size |
| Windows, JPEG and non-interlaced PNG | 64 rows; a JPEG is scaled by the codec to 1/2, 1/4 or 1/8 first |
| Windows, any other format | the full size |
| Android, JPEG | a bitmap sampled to 1/2, 1/4 or 1/8 while that covers the target |
| Android, any other format | the full size |
| Linux, the web, and `rawData` everywhere | the full size |

Where the full size is decoded it is released before `decode()` returns. ImageIO
does not weigh colour by alpha, so on Apple an image that declares alpha and has
at least 1024 * 1024 pixels is first tried as a thumbnail, and decoded again in
full when that shows it to be translucent; a smaller one is decoded in full
directly.

### Threads/ - Event loop and timing

- `EventLoop`: CFRunLoop wrapper with `run()`, `quit()`, `call(Callback)`
- `callAsync(Callback)`: Schedule function on main thread, in posting order
- `AsyncScope` (`AsyncScope.h`): the way an object posts work for itself. Own
  one as a member, post with `async.call([this] { ... })` or
  `async.callAfter(delay, ...)`, and whatever is still queued when the owner is
  destroyed is skipped, with no alive flag or `weak_ptr` in the lambda. The
  owner may be destroyed on any thread: the scope's shared state holds a
  recursive mutex that a posted callback holds while it checks and runs, and
  the destructor takes it to mark the scope dead. A destructor on another
  thread therefore blocks until a running callback returns (so it must not
  hold anything that callback waits for), while one called from inside the
  callback, on the main thread, goes straight through. `call` and `callAfter`
  may be used from any thread while the owner lives;
  `async.callOnMessageThread(func)` runs `func` at once, under the same lock,
  when already on the main thread, and is `call` elsewhere. A sink on a thread
  that can outlive it (a camera or decoder callback) takes `async.wrap(func)`,
  a callable that holds only a weak reference to the scope's state and posts
  `func` with copies of its arguments. On the one-thread web build the same
  calls post to the browser loop
- `callOnMessageThread(func)`: runs `func` before returning on the main thread,
  otherwise `callAsync(func)`. `callOnMessageThread(weak_ptr<T>, func)` calls
  `func(T&)` the same way, only if the target still lives when it runs, and
  holds a strong reference for the call: for an object shared with other
  threads, where `AsyncScope` would need the owner's destructor to wait
- `runFor` (behind `runEventLoopFor`/`runEventLoopUntil`) makes one
  non-blocking pass over what is already queued before it looks at its
  deadline, so a 0 ms pump still runs earlier `callAsync` work; on Windows the
  pass ends at a `WM_EACP_QUEUED_END` thread message it posts behind the queue
- `flushMessageThread(Time::MS timeout = 10 s)`: on the main thread, runs every
  `callAsync` posted before the call, in order (a marker callback and
  `runEventLoopUntil` in 1 ms slices); returns false if the limit ran out
- `isEventLoopRunning()`: whether work handed to `callAsync` will run — true
  under any eacp copy's root loop or a nested pump, from any thread; false
  during app teardown. Ask it before deferring anything that must run
- `canWaitForEventLoop()`: false on the web inside a handler the browser calls
  directly, or in an executable without `eacp-core-nested-pump`; there
  `runEventLoopUntil` and `flushMessageThread` make one pass over the queue
  instead of waiting
- `attachCurrentThreadAsMain()` / `detachCurrentThreadAsMain()`: for eacp
  linked into a plugin whose host owns the loop. Attach once on the host's UI
  thread (creating a `Window` or `EmbeddedView` does it) and the host's pump
  drives this copy's callbacks and timers; a no-op on macOS. Detach on the same
  thread before the image unloads: queued callbacks are dropped, the
  `callAfter` thread stops and, on Windows, the message window and live timers
  go. Both are idempotent
- `stopProcessRootLoop()`: stops the process's root loop when an eacp copy
  runs it, so an app living in a DLL under a thin host executable can quit; a
  no-op under a foreign host such as a DAW
- `callAfter(Time::MS, Callback)`: the same, delayed. One shared scheduler
  thread serves every pending callback, so N deadlines cost one thread, not N;
  `Threads::delay` is built on it (`Threads/CallAfter.cpp`). It is stopped —
  pending callbacks dropped, the thread joined — after the shutdown pass by
  `Apps::run` and by `detachCurrentThreadAsMain` (`stopCallAfterScheduler`),
  but not at `restart()`. A captured object's destructor may call `callAfter`;
  while the thread is stopping, that call is dropped with the rest.
  The web has no such thread: one JS timeout armed for the nearest deadline
  (`EventLoop-Web.cpp`)
- `Timer`: periodic callbacks, taking either `Time::MS` or an integer Hz
- `Mutex`, `RecursiveMutex`, `ScopedLock`, `ScopedRecursiveLock`,
  `ConditionVariable` (`Threads/Mutex.h`, whose deadlines are `Time::Instant`
  and which includes only small standard headers and no platform header):
  public headers use these, never `<mutex>` or `<condition_variable>`, which cost tens of milliseconds per translation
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
  false (a web executable not linked `THREADS`) `start()` prints once and
  runs nothing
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
  (`HttpAsync`'s worker). Where `Platform::hasThreads()` is false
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
- `RealtimeHandOff` (`Threads/RealtimeHandOff.h`): one realtime caller, such as
  an audio callback, trades fixed-size byte blocks with a worker thread. It has
  no GPU in it; `GPU::RealtimeCompute` is the one whose worker runs a compute
  kernel (`Lib/eacp/GPU/README.md`, "A kernel behind an audio callback").
  `exchange(input, parameters, output)` never allocates, locks, logs or blocks,
  and is wait-free with a zero `deadline`, the default; any other lets it spin
  that long for the result. The result due in call k is block
  k - `latencyBlocks`: the previous block by default, the same one at 0, where
  a deadline is what gives the worker time to answer. A due block with no
  result, late, failed or dropped from a full queue (`capacity`), returns
  `HandOffResult::Missed` and is answered by `onMiss`: `RepeatLast` (the last
  fresh output), `Silence`, or `Fallback`, the caller's function run inside
  `exchange()` on the block that is due, in the hand-off's own memory, and so
  bound by the same rules as the caller. The first `latencyBlocks` calls have
  no block due and give zeros. A late result is discarded, never delivered for
  another block. The processor is made, called and destroyed on the worker,
  whose `ThreadOptions` are `options.thread`; until it is made (`isReady()`)
  the policy answers. An idle worker spins for `workerSpin`, then sleeps until
  the caller wakes it through an atomic's `notify_one`. `exchange()` is for one
  thread, the queries for any, and the destructor joins the worker after the
  block it is on, abandoning the queued ones. Where `Platform::hasThreads()` is
  false the worker never starts and the policy answers every block.
  `Tests/Realtime/RealtimeHandOffTests.cpp` holds the calling thread to no heap
  operation at all, on macOS and Linux
- `BlockRing` (`Threads/BlockRing.h`): the ring under it, for one producer and
  one consumer thread, wait-free, with fixed-size byte records written and read
  in place and nothing allocated after construction
- `spinPause()` (`Threads/ThreadUtils.h`): the CPU's pause hint for the body of
  a spin loop, never a system call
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
  `stopProcessRootLoop` is real (see `Docs/Linux.md`, "Source map"). No plugin SDK
  enters eacp; the VST3/CLAP/LV2 wrapper lives in the plugin project

### Network/ - HTTP and WebSocket abstraction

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
  at the end of an idle gap, and at the connect limit if the first connection
  has not reached sending the request (WinHTTP's own connect timeout does not
  end Windows' 2 s of retrying a refused connect); under an idle limit a large body is written in
  64 KiB slices with `WinHttpWriteData`, each one activity. NSURLSession: idle
  is `timeoutIntervalForRequest`; connect has no event, so a task with no
  response and no body byte sent by then is cancelled, and reported as a
  timeout only if it then ended cancelled. Android:
  `setConnectTimeout`/`setReadTimeout`. `timeout` is wall-clock for the whole
  request (each chunk on its own in a parallel download); `idleTimeout` is the
  longest silence and does not cap the total, so a slow but steady download
  survives it. On Apple and the web, which have no connect event,
  `connectTimeout` bounds the time until the response headers arrive or the
  first body byte is sent
- `DownloadProgress::cancel` ends `httpRequest` as well as a download, and a
  stalled one within about 25 ms: NSURLSession's waiting thread waits in
  slices and cancels the task (a task that completed first keeps its result),
  curl drives a cancellable transfer through a multi handle polled every
  25 ms, and WinHTTP's watchdog - started for any request with a progress
  block - closes the handle. Android checks the flag only per body chunk (for
  both), so a stall there lasts until the idle or whole-request timeout. The
  web checks it, and the time limits, from a 50 ms `Timer`
- Streamed responses (`HTTP/HttpStream.h`): `performStreaming` hands the head
  and then each body piece to `ResponseStreamCallbacks` as they arrive, and
  `asyncStreamingRequest` does it on a worker with every callback posted to
  the message thread. NSURLSession's data delegate, curl's header and write
  callbacks, WinHTTP's read loop and the web's `fetch()` reader stream;
  Android's `HttpURLConnection` falls back to the whole body as one piece
  (`HttpStreamWhole.cpp`), which `streamsResponseBodies()` reports, and calls
  `onHead` only for a transfer that succeeded. How the body splits into
  pieces is the network's: a piece may hold several server writes or part of
  one. A declared `Content-Length` over `maxResponseSize` fails before
  `onHead` everywhere; a body with no length fails once it grows past it,
  after the pieces before. With no idle limit a stream waits through any silence: Apple
  lifts NSURLSession's 60 s request timeout and WinHTTP its 30 s receive one.
  The async worker holds at most 1 MiB posted but not yet delivered, waiting
  (and checking for a cancel every 25 ms) while the message thread catches
  up; a piece's bytes are released when its posted callback is run or
  dropped. On the server, `addStreamingResponseRoute`'s writer
  (`StreamedResponseWriter`, `HTTPServer/StreamingBody.cpp`) sends chunks to
  an HTTP/1.1 client, a body ended by the close to an HTTP/1.0 one
  (`Request::httpVersion`), and the headers alone for HEAD or a 1xx, 204 or
  304 status
- `Request::cachePolicy` (default `IgnoreLocalCache`; on Apple the request uses
  `NSURLRequestReloadIgnoringLocalCacheData`, and a request that would have
  used `sharedSession` uses one process-wide session of eacp's own with no
  `URLCache` instead, so nothing is stored either; Android
  `setUseCaches(false)`; the web `cache: "no-store"`; WinHTTP and curl never
  cache). `UseLocalCache` reaches a cache only where the platform keeps one:
  `NSURLCache` on Apple, an `HttpResponseCache` the app installed on Android,
  the browser's HTTP cache on the web
- User-Agent: each backend adds `userAgentToAdd(req)` (`HttpProtocol`), which
  is empty when the request has a User-Agent header and otherwise
  `defaultUserAgent()`: the mutex-guarded value from `setDefaultUserAgent`
  (empty resets), else empty on Apple/Android/web - so NSURLSession,
  HttpURLConnection and `fetch()` send the system's own - and `eacpUserAgent()`
  (`eacp/<project version>`, from `EACP_VERSION_STRING`) on Windows and
  Linux. WinHTTP's process-wide session is opened with `eacpUserAgent()`, but
  the agent is also added per request as a header, so a later
  `setDefaultUserAgent` still applies; a request already sent keeps the agent
  it went out with
- `Request::resumeDownload`: `downloadFile` in `Http.cpp` measures the file,
  adds `Range: bytes=N-`, and calls the backend's `downloadFileFrom(req, path,
  N)`, which picks `DownloadWrite::Replace`/`Append`/`Keep` from the final
  status through `downloadWriteFor`; an appended file that is whole reports
  200 and one a short 206 left incomplete is an error, a 416 for a whole file
  reports 200, any other 416 or a 206 elsewhere starts over without the Range.
  Progress counts the bytes already there; any other answer (a 404, say) is
  returned with the partial file untouched. An `If-Range` header has a changed
  resource sent whole, and a resuming download is never split into parallel
  chunks (`parallelChunks`, one thread each where the server allows ranges;
  one stream on the web). Ranged requests (resume, parallel chunks and their HEAD probe) send
  `Accept-Encoding: identity` unless the caller set one
  (`preferIdentityEncoding`), and WinHTTP skips its decompression for any
  request that names an Accept-Encoding, which it would otherwise replace
- `HTTP::URL` (base, ordered `QueryParameter`s, fragment; `parse`,
  `addParameter`, `toString`) and `parseQueryParameters`, which keeps order
  and repeats. Parameters are added unencoded and encoded once, in order, by
  `toString`; the base is taken verbatim, and one that still carries a `?`
  has the parameters joined on with `&`. `parse` starts the fragment at the
  first `#` and the query at the first `?` before it; a name with no `=`
  reads back with an empty value and is written as `name=`
- Multipart parts come from a path (`addFileField`) or from bytes already in
  memory (`addFileBytes`/`FileField::fromBytes`, no temporary file needed)
- `urlEncode`/`urlDecode` and `parseQueryString` (`HTTP/Http.h`): encoding
  is locale-independent and writes a space as `%20`, so the result is valid
  in a path segment as well as a query value; decoding reads both `%20` and
  `+`
- `HTTP::Server` (`Network/HTTPServer/`, where sockets exist): routes by
  method and path, a path ending in `/*` matching everything under it (an
  exact path wins, then the longest wildcard); `listen(port, handler)` skips
  the routes. Handlers run on the event loop or a thread pool
  (`ServerOptions::threading`); it binds loopback unless
  `bindTo = BindInterface::any`, which can make a host firewall prompt the
  user. `addStreamingRoute` hands the handler a `RequestBodyReader` with only
  the headers read, so it can answer 413 or 400 before the body arrives
  ("Expect: 100-continue" is answered on the first read);
  `addStreamingResponseRoute` reads the body whole and sends what the handler
  writes as it writes it. Both run on the connection's own thread. A request
  still queued on the event loop at `stop()` is answered 503. Apple drives
  the sockets from CFSocket sources on the main run loop and gives each
  streaming request a thread; elsewhere (`HttpServer-Threaded.cpp`) an accept
  thread over `TCP::Listener` reads each request on a thread of its own.
  `eacp-network-json` (`Json.h`) makes typed Miro handlers; an empty body is
  an empty request, malformed JSON a 400.
- `OnlineResource` (`Network/OnlineResource/`): a file an app needs from the
  network, kept under `FilePath::appSupportDirectory() / "Resources"` and
  fetched at most once. A sidecar (`<path>.resource.json`) records the URL,
  the app-declared version and the server's ETag / Last-Modified; a later
  fetch re-downloads on a URL or version change, revalidates with one
  conditional GET when the server gave validators, and otherwise trusts the
  copy; a server that sent no validators is not asked again
  (`Freshness::trust` never asks once a copy is present). The download goes
  to `<path>.part`, a zip is unpacked beside the target, and each is renamed
  into place only once whole, with the sidecar written last, so an
  interrupted fetch never passes for a complete copy and the next one
  replaces it. A `.zip` is unpacked and `path()` is the folder. Three tiers: the
  stateful object (`start()` returning `Threads::Async<Result>`, `cancel()`,
  `progress()` readable from any thread), `fetchAsync(Options)` with the
  callbacks in `Options`, and the blocking `fetch(Options)` for a console app
  that needs the file before its loop runs; `fetch` returns only once the
  transfer has wound down, so exiting straight after is safe. Destroying the
  object cancels its transfer and abandons its Async, so a dead view is never
  called back; `cancel()` lands with the next byte or `Info::timeout`. The
  fetch is split around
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
  platform stacks - Network.framework's `nw_ws` (`WebSocket.mm`), WinHTTP's
  WebSocket API,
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
- `UDP::Socket` (`Network/UDP/Socket.h`, `EACP_HAS_SOCKETS` only): a bound
  datagram socket shaped like `TCP::Connection` - move-only, `bind(port)` (0
  for an ephemeral port, read back from `port()`) either yields an open
  socket or throws `UDP::Error`, a receive past `Options::receiveTimeout`
  throws `UDP::TimeoutError` (zero waits forever). `sendTo(address, bytes)`
  sends one whole datagram (up to `maxDatagramSize`, 65507 bytes) and
  `receive()` returns a `Datagram`: the bytes and the sender's `Address`,
  which a reply passes straight back to `sendTo`. `connect(peer)` sets the
  default destination for `send()` and filters what `receive()` hears;
  `Options` also picks loopback or any interface (`BindInterface`, loopback
  by default as for TCP), IPv4 or IPv6 (an IPv6 socket is dual-stack, an IPv4
  sender reported by its plain IPv4 address) and `SO_BROADCAST`. The backend
  seam is `SocketInternal.h`, implemented by `Socket-Posix.cpp` and
  `Socket-Windows.cpp` (Winsock started once per process, as TCP's is). A
  receive waits on the socket and on TCP's accept waker together (`poll` on
  POSIX, `select` on Windows), which is how `interrupt()` wakes a blocked
  receive on every platform and fails every later one. Both backends raise
  the send and receive buffers to 256 KiB (macOS starts the send buffer at
  9 KiB, below one large datagram) and skip a port-unreachable report left
  by an earlier datagram (`ECONNREFUSED`; on Windows `SIO_UDP_CONNRESET` is
  turned off, else `WSAECONNRESET` fails an unconnected socket's next
  receive). `UDP::AsyncSocket` (`AsyncSocket.h`) is to a `Socket` what
  `IPC::Messenger` is to a `Channel`: it owns a reader thread and delivers
  each datagram to `onDatagram` on the main thread through `callAsync`
  (`onError` once if the socket breaks), sends from any thread, and its
  destructor interrupts, joins and drops deliveries not yet run.
  For a loop that polls every frame, as a game's network code does,
  `tryReceive()` returns the next queued datagram or `nullopt` at once, never
  blocking and never throwing for an empty queue (POSIX: `recvmsg` with
  `MSG_DONTWAIT`; Windows, which has no such flag: a zero-timeout `select`,
  so the socket stays blocking for concurrent sends). Its
  `tryReceive(Span<char>)` form reads into the caller's buffer and reports
  the size, the sender and whether the datagram was truncated, allocating
  nothing. `UDP::resolve(address, family)` looks a host up once into
  `ResolvedAddress`es - plain bytes, family and port, comparable and cheap to
  copy - which `sendTo` takes without asking the resolver again; received
  senders come back in the same form. `Options::bindAddress` binds one local
  address (a name or numeric) in place of loopback or any, and
  `localAddress()` reports what was bound. The sockaddr conversions both
  backends share live in `AddressInternal.h`.
  `Apps/Network/UdpDemo` plays ping-pong between two sockets in one process,
  and its `--listen` and `--send` talk between two copies. Multicast
  (group membership, `SO_REUSEADDR` sharing a port) is not there yet.
- `NetworkInterfaces` (`Network/Interfaces/NetworkInterfaces.h`,
  `EACP_HAS_SOCKETS` only): `list()` names this machine's interfaces with
  their IPv4 and IPv6 addresses, netmasks and prefix lengths, and up and
  loopback flags (`getifaddrs` on POSIX, `GetAdaptersAddresses` on Windows,
  whose adapters go by their friendly name). `isOnLocalSubnet(host)` says
  whether a numeric address shares a subnet with an interface that is up -
  how a game tells a LAN peer from one across the internet; the form taking
  a list checks against one the caller already holds.

### Platform/ - CPU and memory use (`eacp::Platform`)

- `getMemoryUsage()` and `CpuLoadMeter` (`Platform/MachineUsage.h`, not in
  `Core.h`) read this process's and the whole machine's use. Every figure is
  a `std::optional`: 0 is a real reading, empty means there is none.
- `processBytes` is `phys_footprint` on Apple, resident pages on Linux and
  Android, and the private working set on Windows; Windows before the 22H2
  updates of September 2023 gives the whole working set, shared pages included.
- `CpuLoadMeter` keeps the reading each figure is measured from. A failed
  reading, or a process reading with no time elapsed, leaves it in place, so
  the next load covers the longer span; a system tick total that went back
  gives an empty load and becomes the new start.
- Android reports no `systemFraction`, and the web
  (`MachineUsage-Default.cpp`) no figure at all.

### Process/ - Child process launch and control (`eacp::Processes`)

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
- `captureOutput = false` lets the child write straight to the launcher's
  stdio, for long-running children whose output would otherwise pile up.
  `detached` launches a child that outlives both the `Process` and the
  launcher (an updater starting its replacement), with no capture; on POSIX it
  is not reaped until the launcher exits. `noWindow` (Windows only) keeps a
  console-subsystem child started from a GUI app from opening a console
- `newProcessGroup` starts the child in a group of its own, which
  `requestStop()` and `sendSignal()` signal as a whole. On Windows the child
  then starts with Ctrl+C disabled (`SetConsoleCtrlHandler(nullptr, FALSE)`
  turns it back on); on POSIX the group is a background group of the terminal, so a child reading
  the terminal it inherited is stopped by `SIGTTIN`
- `killDescendants` makes `terminate()`, `kill()` and destroying the
  `Process` before `wait()` end everything the child started, even after the
  child itself exited: a job object on Windows, the child's process group on
  POSIX (a process that moved to another group, as ninja's jobs do, is not
  reached). The child leaves the terminal's foreground group, and if the
  launcher dies without destroying the `Process` its descendants run on
- `timeLimit` bounds `run()`, `runAsync()` and `Process::wait()`, counted from
  launch. When it passes, the child gets `kill()`, reading its output stops even
  if a descendant still holds the pipes, and `timedOut` is set with the output
  read so far. `exited` is then true and `exitCode` is the killed child's (137 on
  POSIX, 1 on Windows), or its own if it had exited and only a descendant kept
  the pipes open. Descendants run on unless `killDescendants` is set. Nothing
  enforces the limit on a `Process` nobody waits for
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
- `sendSignal(signal)` is `requestStop()` with a signal of the caller's choice,
  for a wrapper that forwards the one it received (`wait()` then returns 128
  plus the signal if it ended the child). POSIX only: false on Windows. It takes
  the reap lock, so call it from a thread, never from a signal handler
- Starting a `Process` ignores SIGPIPE in the launcher (POSIX). The child still
  starts with the default SIGPIPE, unless it was ignored before the first
  `Process`; every other ignored signal is inherited as it is
- Tests: the `ProcessTests` binary (`Tests/Core/Process/`), whose own `main`
  runs it as a child in a mode (`--process-child echoInput`, ...) so the cases
  need no shell; `ProcessTests.cpp` (POSIX), `ProcessTests-Windows.cpp` (the
  same options through cmd.exe), `ProcessTokeniseTests.cpp` (everywhere)
- POSIX impl (`Process-Posix.cpp`, fork/exec) shared by macOS, Linux and
  Android; Windows uses
  `CreateProcessW` (`Process-Windows.cpp`); iOS and the web launch nothing
  (`Process-Default.cpp`: `launched()` false). Without threads `runAsync` and
  `BuildRunner` run their job on a later loop turn through `callAsync`
- `WasmJob` (`Process/WasmJob.h`): on the web, a WebAssembly program run in a
  web worker with its events on the main thread ([Web.md](Web.md),
  "WebAssembly jobs"); on every other platform it reports a crash
  (`WasmJob-Default.cpp`)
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

### Sensors/ - Device motion (`eacp::Motion`)

- `Motion::Sensor` (`Sensors/Motion.h`): `start(Options)` with an
  `updateInterval` in seconds, `stop()`, `isRunning()`, `latest()`, and
  `onSample`, called on the main thread with a `Sample`: the attitude (roll,
  pitch, yaw and a quaternion), the bias-corrected rotation rate in rad/s,
  gravity and user acceleration in g, and a timestamp. `isAvailable()` answers
  whether the device has device motion at all.
- iOS (`Motion-iOS.mm`) is CoreMotion's device motion, on the main operation
  queue, with `CMAttitudeReferenceFrameXArbitraryZVertical`: the yaw is
  relative to the heading when updates began (the first running `Sensor`),
  not north. Every `Sensor` shares
  one `CMMotionManager`, as Apple asks, at the shortest interval any running
  one wants. No Info.plist key or prompt: `NSMotionUsageDescription` is only
  for `CMMotionActivityManager`/`CMPedometer`, which this does not use. The
  simulator has no device motion. Everywhere else (`Motion-Default.cpp`:
  macOS, Windows, Linux, Android, the web) `isAvailable()` is false and
  `start()` returns false.
- Values are in the device's own portrait frame (x right, y up the screen, z
  out of it), whatever the interface orientation.
  `Sample::deviceOrientation()`/`toDeviceOrientation(Quaternion)` give the web
  `DeviceOrientationEvent`'s alpha, beta and gamma in degrees, by the W3C
  spec's own conversion (`Tests/Core/MotionTests.cpp`): alpha about z in
  [0, 360), beta about x in [-180, 180) (positive tilting the top up), gamma
  about y in [-90, 90) (positive tilting the right edge down), all zero lying
  flat face up at the reference heading. At the poles (beta at exactly ±90)
  alpha takes the whole rotation about the vertical and gamma is 0. The
  attitude's pitch is in [-π/2, π/2], roll and yaw in [-π, π]; gravity is a
  unit vector (z is -1 lying flat face up).
  `Apps/UI/MotionDemo` is the hand check on a device.

```cpp
auto sensor = Motion::Sensor {};
sensor.onSample = [](const Motion::Sample& sample)
{
    auto tilt = sample.deviceOrientation();
    ...
};
sensor.start({.updateInterval = 1.0 / 60.0});
```

### ObjC/ - Memory management bridge

- `Ptr<T>`: RAII smart pointer for Objective-C objects (handles retain/release)
- `CFRef<T>`: RAII wrapper for Core Foundation types
- `AutoReleasePool`: RAII wrapper for NSAutoreleasePool

### Utils/ - Generic patterns

- `FilePath::appSupportDirectory()` / `appCacheDirectory()`: this app's own
  folder under the per-user data and cache roots, `<root>/<Company>/<App>`.
  The names come from the embedded `AppInfo.json` (`Platform::getAppName`,
  `getCompanyName`; the company is the target's `EACP_COMPANY_NAME` property
  or the variable of that name, and its level is omitted when empty); an app
  with no `AppInfo` is named after its executable (`Files::executablePath`).
  `Platform::overrideAppName(name)` renames the app for the rest of the
  process (an empty name undoes it, `getAppNameOverride()` reads it):
  `getAppName()`, these folders and the Windows WebView2 data folder follow
  it, which is how each gallery demo keeps folders of its own.
  The two-argument overloads take the names instead.
  `Platform::getAppId()` reads the target's `BUNDLE_ID` from the same file,
  empty without one; a Linux window with no `appId` of its own uses it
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
  `writeFileAt` (positional, never truncates). `writeFileAtomically` writes a
  temporary sibling and renames it over the target, so a power loss or a full
  disk leaves the original. On Windows the rename is POSIX-style: a reader
  that opened the file with `FILE_SHARE_DELETE` keeps reading the old one
  (one that did not, as `fopen` and `std::fstream` do not, makes the save
  throw until it closes the file), and a read-only file is replaced and stays
  read-only; FAT, exFAT, many network shares and Windows 10 before 1709 still
  replace a read-only file, but not an open one. Naming mirrors JUCE so ported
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
  function) since selection has no portable form; iOS (`FilesOpen-iOS.mm`)
  shows a file in a `UIDocumentInteractionController` over the topmost view
  controller (`Core/App/Presenting-iOS.h`, as alerts and the share sheet;
  a Quick Look preview, else the "Open in..." menu), refuses a
  directory, answers `false` to a reveal, and opens URLs with `UIApplication`
  `openURL:options:completionHandler:`, which `openExternalURL` now goes
  through there too; Android and the web (`FilesOpen-Default.cpp`) answer
  `false`. `true` means launched, which on Linux is only that `xdg-open`
  started and on iOS that the preview or menu came up; an iOS call off the
  main thread is handed to it and answers `true`. Tests cover the refusals and the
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
  `extractAll` reads names as UTF-8 with `\` taken as `/`, skips an entry that
  would land outside the target directory (an absolute path, or one climbing
  through `..`), carries on past a failed or skipped entry and returns false
  if there was one. `ExtractProgress` counts every entry, directories and
  skipped ones included, in the uncompressed sizes the archive declares, so
  both counters reach their totals.
  `extract` (one entry to a file) and `extractAll` stream through
  `mz_zip_reader_extract_iter_*` into a `FileWriter`, one
  `Zip::extractChunkSize` (1 MiB) buffer per call, never the whole entry, and
  take an optional `ExtractProgressFunc` called before, per chunk and per
  entry, whose `false` cancels and removes the file being written.
  `Zip::compress`/`decompress` deflate a single blob as a zlib stream. It is
  compiled with `MINIZ_NO_STDIO`: every file goes through `MemoryMappedFile`,
  `FileWriter` and `Files::writeFile`, so UTF-8 paths take the same route as
  everything else. `Apps/Console/Zip` is the worked example.

## GPU rendering in a component tree (`Lib/eacp/UI/Component/GPUComponent`)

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
`Apps/UI/GPUComponents` (`Gallery --demo GPUComponents out.png [tab]` renders headless) the
stress test.

## CPU compute (`Lib/eacp/GPU/CpuCompute`)

`eacp-cpu-compute` (namespace `eacp::GPU::CpuCompute`, force-optimised in
every configuration) interprets the `ShaderGraph` a compute kernel records, on
the calling thread over plain arrays, linking `eacp-gpu-codegen` and ESIMD alone. It rests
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
`GPU::RealtimeCompute` runs a kernel on the GPU from an audio callback, with
this interpreter as an optional answer to late blocks: the same README, "A
kernel behind an audio callback".

## DXC at run time (`Lib/eacp/GPU/Shader/Dxc.h`)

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

## ML (`Lib/eacp/ML`)

Two targets. `eacp-ml-graph` (every platform; links `eacp-core` and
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
empty. `MLGraphTests` (88 cases in nine `MLGraph…/` groups, so ctest runs
them in parallel) builds everywhere but iOS, the web (under node) included.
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

## Vision (`Lib/eacp/Vision`)

`eacp-vision` (every platform with `EACP_HAS_DRAW`; links `eacp-graphics`, and
`eacp-camera` where capture exists) is hand pose, `Vision/HandPose.h`,
namespace `eacp::Vision`. `detectHands(Image, HandPoseOptions)` blocks for one
detection on any thread; `HandPoseDetector` takes a `Cameras::CameraFrame`
(from inside the camera's frame callback: on Apple its `CVPixelBuffer` is
retained, not copied) or a `Graphics::Image` (shared, not copied), runs the
detection as a `PoolTask` on `ThreadPool::shared()`, and delivers
`onResult` on the main thread. One detection is in flight at a time: a frame
offered before the last result was delivered is dropped and `process`
returns false, so a camera faster than the detector costs only the skipped
frames. The detector is built and destroyed on the main thread; a result still
in flight when it goes is dropped.

A `HandPoseResult` holds each `Hand`'s `Chirality`, overall confidence and 21
`HandJointPoint`s (position and confidence, 0 for a joint the backend did not
place, whose position is then (0, 0)), plus the upright image size and the
frame's timestamp. Positions are normalized 0..1 with the origin at the
top-left and y down, in the frame turned upright by its `rotationDegrees`
(`toUpright`, the clockwise turn `CameraView` draws) and never mirrored: a
mirrored preview draws `Hand::mirrored()`, which flips x and keeps the
chirality. `HandJoint` is in MediaPipe Hands' landmark order, so its value is
the MediaPipe index, `getMediaPipeName` gives the `HandLandmark` name and
`getHandConnections()` is `HAND_CONNECTIONS` in its order. Vision's names
differ in two ways: the thumb's MCP is `ThumbMP`, and the pinky is `Little`.
Chirality is the backend's call on the image as given; MediaPipe labels its
input as if it were a selfie, so on an unmirrored image its "Left" is a
`Chirality::right`.

Apple (`HandPose-Apple.mm`): `VNDetectHumanHandPoseRequest` with
`maximumHandCount` from `HandPoseOptions::maxHands`, through a
`VNImageRequestHandler` over the pixel buffer or a `CGImage` wrapping the
Image's own pixels, orientation up; chirality needs macOS 12 or iOS 15 and is
`unknown` before. Everywhere else (`HandPose-Default.cpp`)
`isHandPoseAvailable()` is false and every detection answers, through the
same path, with an empty result whose `isSupported` is false. `VisionTests`
checks the joint order and bones against MediaPipe's, the conversions, the
frame dropping and the destroyed-detector drop, and on Apple runs Vision over
generated grey images and a `CVPixelBuffer` camera frame, none with a hand.
`HandPoseDemo` (`Apps/Camera`) draws the hands over the live camera.

## Share (`Lib/eacp/Share`)

`eacp-share` (`EACP_HAS_DRAW`; links `eacp-graphics` for the anchor view) is
`Share::shareAsync`, the system share sheet for files, a text and a URL, and
`Share::saveToPhotosAsync`, an image or a video added to the user's photo
library. A library of its own so only an app that shares links the Photos
framework. Both are callable from any thread and answer on the main thread,
once, on a later turn (`ShareResult`: `shared`, `cancelled`, `failed`,
`unsupported`; `SaveToPhotosResult`: `saved`, `denied`, `failed`,
`unsupported`), and `canShare()`/`canSaveToPhotos()` say beforehand what the
platform can do. `Share.cpp` checks the arguments on every platform (nothing
to share, a missing file, a photo file whose extension is neither an image's
nor a video's: `failed`) and answers `failed` while headless, before any
platform code is reached.

- iOS: `UIActivityViewController` presented over the topmost view controller
  of the foreground scene (`Core/App/Presenting-iOS.h`, shared with
  `showAlert`), retried for up to five seconds while there is none. On iPad
  the popover points at `ShareOptions::anchorView`/`anchorBounds`, or sits in
  the middle of the window with no arrow when there is no anchor.
- macOS: `NSSharingServicePicker` shown by the anchor (else the key window's
  content view); `shared` comes from the chosen service's delegate, which
  some services never call.
- Both: Photos with `PHAccessLevelAddOnly`, asked on the first save, then a
  `PHAssetCreationRequest` with the file as its photo or video resource.
  The app's Info.plist must carry `NSPhotoLibraryAddUsageDescription`
  (`eacp_add_plist_entries`, or `PLIST` on a demo): the system ends an app
  that asks without one, so `canSaveToPhotos()` is false without it and the
  save answers `unsupported`. A sandboxed macOS app also needs the
  `com.apple.security.personal-information.photos-library` entitlement.
- Windows, Linux, Android and the web: `Share-Default.cpp`, `canShare()` and
  `canSaveToPhotos()` false, every call `unsupported`.

`Tests/Share` (headless) covers the argument checks, the photo kinds and the
async contract on every lane; `Apps/Video/ShareDemo` is the hand check of the
sheet, the popover anchor and the photo library.

## Windows devices (`Lib/eacp/Graphics/DComp-Windows.h`)

Drawing on Windows stands on three process-wide tiers, built on first use,
each needing the one before it:

- the DirectWrite and Direct2D factories, which need no device: text
  measuring, shaping and path geometry;
- the D3D11 and Direct2D device pair: off-screen drawing (`renderToImage`);
- the DirectComposition device: everything that reaches the screen.

A session with no desktop compositor (a service, a CI runner, a job started
over ssh into session 0, some plugin hosts) fails the last tier, typically
with `E_ACCESSDENIED`. Then `getCompositionDevice()` is null and
`isCompositorInitialized()` false: views draw nothing, while text and
`renderToImage` still work. `EACP_DCOMP_UNAVAILABLE=1`, set before the first
graphics call, forces that state on a desktop that has a compositor. A tier
that fails is logged and left empty, along with the ones above it; nothing
throws into the host.

Everything here is main-thread only. Nothing reaches the screen until
`commitComposition()`, so a render pass commits once at the end.

DirectComposition binds its rendering device at creation, so a lost device
invalidates every target, visual and surface. `handleDeviceLossIfNeeded(hr)`
replaces the devices and moves `getCompositionGeneration()`; holders compare
it with their own stamp and rebuild. Listeners added through
`addRenderingDeviceReplacedListener` (eacp-gpu's device and swapchains) run
after the composition hosts rebuild. A failed replacement leaves the devices
null and retries from the event loop, backing off from 0.5 s to 30 s;
`retryDeviceRecoveryIfDue()` runs a due attempt for a process that never pumps
the loop, and `resumeDeviceRecovery()` restarts one a detached hosted copy
dropped. The factories survive a device loss, and text laid out against them
stays valid.

The devices are never destroyed by static destructors: in a plug-in those run
under the loader lock, where releasing a device hangs the host. A plug-in
calls `releaseSharedDevices()` (`Graphics/SharedDevices.h`) at module exit,
after every window, view and GPU resource built on the devices is gone;
without it the devices leak. Before releasing the compositor it runs the
`addSharedDevicesReleaseListener` callbacks, last registered first: each
process-wide holder of objects built on the D3D12 device (`ReleasableShared`),
which registers once its object first exists, then eacp-gpu's device itself.
Calling it again, or with nothing built, does nothing; on other platforms both
calls do nothing.

## Key Design Patterns

- **Pimpl**: Platform-specific implementations hidden behind abstract interfaces
- **Template Factory**: `run<T>()` creates applications from user-defined structs
- **RAII**: Automatic resource cleanup via C++ destructors, especially for ObjC/CF objects
- **View Hierarchy**: Composable UI through `addSubview()`/`removeSubview()`

## Framework Dependencies

macOS: Foundation, Cocoa, IOKit, CoreVideo, CoreGraphics, CoreText, Metal,
GameController, for `eacp-ml` Core ML and Accelerate, for `eacp-share`
Photos (iOS too), and for `eacp-vision` Vision.
iOS: the same with UIKit in place of Cocoa, plus PhotosUI and
UniformTypeIdentifiers for the photo-library and document pickers, and
CoreMotion for `Motion`.
Windows: Direct2D, DirectWrite, D3D11/D3D12, DXGI, DirectComposition, WinHTTP.
Linux: pthreads, libcurl, wayland-client, wayland-cursor, xkbcommon, libdecor,
xcb with xcb-xkb, xkbcommon-x11, xcb-randr, xcb-xfixes, xcb-cursor,
xcb-icccm and xcb-xinput, FreeType, HarfBuzz and fontconfig, plus the Vulkan
loader, opened with `dlopen` rather than linked, and for the `WebView` where
it is installed WebKitGTK 4.1 (linked by `eacp-webkit-helper` alone) or WPE
WebKit 2.0.
Android: android, log, jnigraphics, the Vulkan loader the same way, and
`java.net`/`javax.net.ssl` through JNI for the network; no libcurl.
Web: no system library; Emscripten's ports instead (`emdawnwebgpu` for WebGPU,
`freetype` and `harfbuzz` for text), and the runtime's `fetch()` and
`WebSocket` through `Http-Web.js` and `WebSocket-Web.js`, JS libraries
`eacp-network` adds to the link.
