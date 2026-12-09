set(CMAKE_FOLDER Examples/Graphics)

# The Graphics demos, in the example gallery under Graphics
# (Apps/Gallery/Gallery.cmake): `Gallery --demo Todo` runs one directly.

# The component tier: a window and a glyph rasterizer are all these need.
if (EACP_HAS_TEXT)
    eacp_add_demo(GUI
            SOURCES GUI/Main.cpp
            LINKS eacp-ui
            DISPLAY_NAME "GUI App"
            BUNDLE_ID "com.eacp.guiapp"
            DESCRIPTION "A tour of the drawing API: boxes, gradients, text and animation.")

    eacp_add_demo(TaskBoard
            SOURCES ComplexGUI/TaskBoard.cpp
            LINKS eacp-ui
            DISPLAY_NAME "Task Board"
            BUNDLE_ID "com.eacp.taskboard"
            DESCRIPTION "Cards dragged between columns with drag and drop.")

    eacp_add_demo(Todo
            SOURCES Todo/Main.cpp
            LINKS eacp-ui
            DISPLAY_NAME "Todo App"
            BUNDLE_ID "com.eacp.todoapp"
            DESCRIPTION "A todo list with text editing and keyboard focus.")

    # Key events and the clipboard, shown live.
    eacp_add_demo(KeyInspector
            SOURCES KeyInspector/Main.cpp
            LINKS eacp-ui
            DISPLAY_NAME "Key Inspector"
            BUNDLE_ID "com.eacp.keyinspector"
            DESCRIPTION "Every key event and the clipboard, shown live as they arrive.")
endif ()

# A page has no host view to embed in and no tray.
if (EACP_HAS_TEXT AND NOT IOS AND NOT EMSCRIPTEN)
    eacp_add_demo(EmbeddedViewDemo
            SOURCES EmbeddedViewDemo/Main.cpp
            LINKS eacp-ui
            DISPLAY_NAME "Embedded View Demo"
            BUNDLE_ID "com.eacp.embeddedviewdemo"
            DESCRIPTION "A component tree inside a native view a fake plugin host provides.")

    # A menu-bar-only app: LSUIElement makes macOS launch it as an accessory (no
    # Dock icon) without a flash before setDockIconVisible(false). A gallery
    # bundle cannot say that for one demo, so on Apple it is its own app.
    if (APPLE)
        set(tray_app_standalone STANDALONE)
    endif ()

    eacp_add_demo(TrayApp ${tray_app_standalone}
            SOURCES TrayApp/Main.cpp
            LINKS eacp-ui
            DISPLAY_NAME "Tray App"
            BUNDLE_ID "com.eacp.trayapp"
            PLIST LSUIElement TRUE
            DESCRIPTION "An icon in the menu bar or notification area with a panel of its own.")
endif ()

if (EACP_HAS_TEXT AND NOT IOS)
    # Menu items greying themselves out from live state, with the bar installed
    # once. iOS has no menu bar, so this is desktop-only.
    eacp_add_demo(MenuBarApp
            SOURCES MenuBarApp/Main.cpp
            LINKS eacp-ui
            DISPLAY_NAME "Menu Bar App"
            BUNDLE_ID "com.eacp.menubarapp"
            DESCRIPTION "Menu items that grey themselves out from live application state.")

    # The pointer changing shape per region of one view, which is what a
    # GPU-drawn UI needs and a per-view cursor cannot do. No pointer on iOS.
    eacp_add_demo(CursorShapes
            SOURCES CursorShapes/Main.cpp
            LINKS eacp-ui
            DISPLAY_NAME "Cursor Shapes"
            BUNDLE_ID "com.eacp.cursorshapes"
            DESCRIPTION "The pointer changing shape per region of one view.")
endif ()

# Two processes, one typed RPC bridge over IPC, the second launched by the first.
if (EACP_HAS_TEXT AND EACP_HAS_SOCKETS AND NOT IOS)
    eacp_add_demo(IpcDemo
            SOURCES IpcDemo/Main.cpp
            LINKS eacp-ui eacp-network-rpc
            DISPLAY_NAME "IPC Demo"
            BUNDLE_ID "com.eacp.ipcdemo"
            DESCRIPTION "Two processes, two windows, clicks sent over a typed IPC RPC bridge.")
endif ()

# Snapshot capture is portable (macOS + Windows); the Screen mode falls back
# gracefully where it is not yet available.
if (EACP_HAS_TEXT AND EACP_HAS_CAPTURE AND NOT IOS)
    eacp_add_demo(VideoRecorderDemo
            SOURCES VideoRecorderDemo/Main.cpp
            LINKS eacp-ui eacp-video
            DISPLAY_NAME "VideoRecorderDemo"
            BUNDLE_ID "com.eacp.videorecorderdemo"
            DESCRIPTION "An animated view recorded to a video file in Downloads.")
endif ()

# These paint through the platform's own 2D Context and its fonts.
if (EACP_HAS_CONTEXT)
    # Apps::showAlert: each icon, a cancel button, five buttons and one raised
    # from a worker thread, with the answer written beside them.
    eacp_add_demo(AlertDemo
            SOURCES AlertDemo/Main.cpp
            LINKS eacp-graphics
            DISPLAY_NAME "Alert Demo"
            BUNDLE_ID "com.eacp.alertdemo"
            DESCRIPTION "Every kind of alert, its buttons, and one raised from a worker thread.")
endif ()

if (EACP_HAS_CONTEXT AND NOT IOS)
    # Apps::setAppBadge, which needs a Dock tile or a taskbar button to draw on
    # and has neither on iOS.
    eacp_add_demo(AppBadge
            SOURCES AppBadge/Main.cpp
            LINKS eacp-graphics
            DISPLAY_NAME "App Badge"
            BUNDLE_ID "com.eacp.appbadge"
            DESCRIPTION "An unread count on the Dock tile or taskbar button.")

    # Window::getPosition / setPosition / WindowEvents::onMoved. iOS has one
    # window and it fills the screen, so there is nothing to place.
    eacp_add_demo(WindowPosition
            SOURCES WindowPosition/Main.cpp
            LINKS eacp-graphics
            DISPLAY_NAME "Window Position"
            BUNDLE_ID "com.eacp.windowposition"
            DESCRIPTION "A window's position read, followed and set to a work-area corner.")
endif ()
