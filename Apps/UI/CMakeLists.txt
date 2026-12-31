# The component-tier demos, in the example gallery under UI
# (Apps/Gallery/Gallery.cmake): `Gallery --demo WidgetGallery 1` runs one
# directly, with its own arguments after its name.

# A widget tree inside one GPUView: component-tier layout, painting, clipping
# and hit testing, with the batch-break count reported on screen.
eacp_add_demo(ComponentTree
        SOURCES ComponentTree/Main.cpp
        LINKS eacp-ui
        ORIENTATION portrait
        DESCRIPTION "48 channel strips laid out, clipped and hit-tested in one GPUView.")

# The same tier asking for more vector shapes than the shared coverage atlas can
# hold, which is the one limit in it that a real interface can reach.
eacp_add_demo(AtlasCeiling
        SOURCES AtlasCeiling/Main.cpp
        LINKS eacp-ui
        DESCRIPTION "More vector shapes than the coverage atlas holds, scrolling past.")

# Pictures in the tier: one image drawn at every size down from its own, a row
# of icons out of one texture, a photo under a rounded clip, and the draw count
# each of them cost.
eacp_add_demo(Images
        SOURCES Images/Main.cpp
        LINKS eacp-ui
        DESCRIPTION "Images at every size, icons from one texture, a photo under a clip.")

# The blurred rounded box every card, dialog and dropdown sits on, at rising
# blurs, spreads and radii -- and the batch break it does not cost, a shadow
# being the same distance field a fill is read through a wider ramp.
eacp_add_demo(Shadows
        SOURCES Shadows/Main.cpp
        LINKS eacp-ui
        DESCRIPTION "Blurred rounded-box shadows at rising blurs, spreads and radii.")

# The one thing in the tier that is not upright: a layer composited through a
# matrix -- turned, scaled, skewed, and one inside another -- with a card
# spinning on a count of no layers rendered, a transform being read where the
# quad is drawn rather than where the content was.
eacp_add_demo(Transforms
        SOURCES Transforms/Main.cpp
        LINKS eacp-ui
        DESCRIPTION "Layers composited through a matrix: turned, scaled, skewed, nested.")

# A 16:9 canvas under a header and beside an inspector that keep their own
# size: WindowOptions::sizeConstraint with an AspectRatioLock, the one object
# the window enforces and the layout reads, so nothing answers a resize.
eacp_add_demo(AspectLock
        SOURCES AspectLock/Main.cpp
        LINKS eacp-ui
        DESCRIPTION "A 16:9 canvas the window keeps in ratio through an AspectRatioLock.")

# The system chrome around a full-screen window, changed while it is up: the
# status bar, the home indicator, a deferred edge gesture and the orientations,
# locked to the current one at a tap. iOS acts on them; elsewhere it says not.
eacp_add_demo(SystemChromeDemo
        SOURCES SystemChromeDemo/Main.cpp
        LINKS eacp-ui
        DISPLAY_NAME "System Chrome Demo"
        BUNDLE_ID "com.eacp.systemchromedemo"
        DESCRIPTION "Status bar, home indicator and orientation lock, changed at run time.")

# The stock widgets under one tab bar: every callback of every control written
# into a log beside them, so a gesture is one start and one end around the
# values it produced -- and a list of ten thousand rows that is one component,
# because a row is something a model paints rather than something the tree holds.
eacp_add_demo(WidgetGallery
        SOURCES WidgetGallery/Main.cpp
        LINKS eacp-ui
        DESCRIPTION "The stock widgets with every callback logged, and a 10,000-row list.")

# One Graphics::MenuBar through setApplicationMenuBar, its items greying and
# ticking from state the window prints: the system bar on macOS, the window's
# on Windows, and on Linux a bar drawn in the window above the content.
eacp_add_demo(MenuBarDemo
        SOURCES MenuBarDemo/Main.cpp
        LINKS eacp-ui
        DESCRIPTION "An application menu bar whose items grey out and tick from state.")

# Apps::showAlert: each icon, a cancel button, five buttons and one raised from
# a worker thread, with the answer written beside them; the hand check of every
# platform's dialog.
eacp_add_demo(AlertDemo
        SOURCES AlertDemo/Main.cpp
        LINKS eacp-ui
        DISPLAY_NAME "Alert Demo"
        BUNDLE_ID "com.eacp.alertdemo"
        DESCRIPTION "Every kind of alert, its buttons, and one raised from a worker thread.")

# The async file, folder, save and photo-library choosers, one button each,
# with every picked path and its size listed beside them; the hand check of
# every platform's chooser, multiple selection included.
eacp_add_demo(FilePickerDemo
        SOURCES FilePickerDemo/Main.cpp
        LINKS eacp-ui
        DISPLAY_NAME "File Picker Demo"
        BUNDLE_ID "com.eacp.filepickerdemo"
        DESCRIPTION "Files, several files, photos and videos, a folder and a save panel.")

# Apps::KeepScreenAwake: two holders behind two checkboxes, with whether the
# platform can keep the screen awake and whether it is being asked to.
eacp_add_demo(ScreenAwakeDemo
        SOURCES ScreenAwakeDemo/Main.cpp
        LINKS eacp-ui
        DISPLAY_NAME "Screen Awake Demo"
        BUNDLE_ID "com.eacp.screenawakedemo"
        DESCRIPTION "Keeps the display from sleeping while either of two holders is on.")

# The OnlineResources registry as a list: DownloadAndPlay's clips, each with
# whether it is on disk, a progress bar while one is fetched, and one button
# that empties the folder both apps share (named in the source, so the demo's
# own company and name do not matter).
eacp_add_demo(ResourceMonitor
        SOURCES ResourceMonitor/Main.cpp
        LINKS eacp-ui-network
        DISPLAY_NAME "Resource Monitor"
        ORIENTATION portrait
        DESCRIPTION "DownloadAndPlay's clips as a list: on disk or not, fetched, cleared.")

# The same catalogue DownloadAndPlay offers, embedded from its directory so the
# two stay one list: what is fetched here plays there.
eacp_demo_target(resource_monitor_target ResourceMonitor)
res_embed_add(${resource_monitor_target}
        FILES     "${CMAKE_SOURCE_DIR}/Apps/Video/DownloadAndPlay/Clips.json"
        NAMESPACE ResourceMonitorClips
        CATEGORY  ResourceMonitorClips)

# Every finger as a disc labelled with its id, position and radius, the count
# and the safe-area insets in a corner: View's touch API, with the mouse as one
# finger on a desktop.
eacp_add_demo(TouchDemo
        SOURCES TouchDemo/Main.cpp
        LINKS eacp-ui
        DISPLAY_NAME "Touch Demo"
        DESCRIPTION "Every finger as a labelled disc, with the mouse as one finger.")

# A card on a board, panned, pinched, rotated, double-tapped and long-pressed
# through UI gestures attached to the board, beside a slider that keeps its own
# drags: one recogniser layer fed the same pointers on every platform.
eacp_add_demo(Gestures
        SOURCES Gestures/Main.cpp
        LINKS eacp-ui
        DESCRIPTION "Pan, pinch, rotate, double tap and long press a card on a board.")

# Haptics: a button for every tap the API offers, and a pad playing a
# transient on each press, harder towards the top and sharper towards the
# right; the hand check of UIKit's and Core Haptics' taps on an iPhone and
# NSHapticFeedbackManager's on a Force Touch trackpad.
eacp_add_demo(HapticsDemo
        SOURCES HapticsDemo/Main.cpp
        LINKS eacp-ui
        DISPLAY_NAME "Haptics Demo"
        DESCRIPTION "Every haptic tap on a button, and a pad that taps on each press.")

# Every control of a game controller doing something visible, through
# GameInput's gamepads: a disc the sticks move and aim, triggers that fire and
# shield, buttons that each do a thing and announce it, and a panel of all
# fifteen buttons and six axes named as the controller's family prints them.
eacp_add_demo(GamepadDemo
        SOURCES GamepadDemo/Main.cpp
        LINKS eacp-ui
        DISPLAY_NAME "Gamepad Demo"
        DESCRIPTION "Every button and axis of a game controller moving something on screen.")

# Motion::Sensor: the DeviceOrientationEvent angles, attitude, rotation rate,
# gravity and user acceleration written out, and a bubble level gravity moves.
# Only an iPhone or iPad has device motion; elsewhere it says so.
eacp_add_demo(MotionDemo
        SOURCES MotionDemo/Main.cpp
        LINKS eacp-ui
        DISPLAY_NAME "Motion Demo"
        BUNDLE_ID "com.eacp.motiondemo"
        DESCRIPTION "Device tilt, rotation rate and gravity from the motion sensors.")

# ShapeBatch's retained blocks in a plain GPUView: thousands of static tiles
# recorded once, spinners that change only their transform, immediate overlays
# on top, and per-frame counts of what was recorded, uploaded and drawn.
eacp_add_demo(RetainedShapes
        SOURCES RetainedShapes/Main.cpp
        LINKS eacp-ui
        DISPLAY_NAME "Retained Shapes"
        DESCRIPTION "Thousands of retained tiles and spinners, with per-frame upload counts.")

# A gallery of SVG documents through the component tier, one at a time, with
# what each one costs the coverage atlas read out beneath it.
eacp_add_demo(SVGDocument
        SOURCES SVGDocument/Main.cpp
        LINKS eacp-svg eacp-ui
        DISPLAY_NAME "SVG Document"
        DESCRIPTION "SVG documents drawn one at a time, with their coverage-atlas cost.")

# GPUComponent under stress: six kinds of custom GPU rendering inside the tree,
# up to 64 at once in a scrolling grid, stacked under widgets and a captured
# group, and added, deleted and reparented while they animate.
eacp_add_demo(GPUComponents
        SOURCES GPUComponents/Main.cpp GPUComponents/Tiles.cpp
                GPUComponents/Panels.cpp
        LINKS eacp-ui
        DESCRIPTION "Up to 64 GPUComponents animating, stacked, added and reparented.")

# A ThreadPool fractal beside a spinner that stutters without threads; on the
# web the Gallery's copy has none and ParallelFractalThreads (WEB_THREADS) has.
eacp_add_demo(ParallelFractal
        SOURCES ParallelFractal/Main.cpp
        LINKS eacp-ui
        WEB_THREADS
        DISPLAY_NAME "Parallel Fractal"
        DESCRIPTION "A fractal split across a thread pool, beside a spinner.")

# One panel drawn by this process beside the same panel drawn by a second one
# through UI::RemoteView, which is this executable started again.
if (EACP_HAS_THREADS AND EACP_HAS_SOCKETS AND NOT IOS AND NOT ANDROID)
    eacp_add_demo(RemoteViewDemo
            SOURCES RemoteViewDemo/Main.cpp RemoteViewDemo/DemoPanel.cpp
                    RemoteViewDemo/RemotePane.cpp
            LINKS eacp-ui-network
            DISPLAY_NAME "Remote View Demo"
            DESCRIPTION "A panel from another process docked beside the same one from this.")
endif ()

# A layout function rebuilt and reloaded on save under EACP_HOT_RELOAD, and
# compiled into the app as it stands otherwise. It stays an app of its own: the
# library it reloads belongs to one executable.
add_subdirectory(HotReload)
