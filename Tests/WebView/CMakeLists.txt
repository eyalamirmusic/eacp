# The bridge over a ScriptHost that is not a WebView. Its own executable,
# linking eacp-webview-bridge and nothing else, because that is the claim
# being tested: the bridge, the shim and the state binders stand up with no
# native web runtime under them, so it builds and runs everywhere.
nano_add_executable(ScriptHostTests
        SOURCES ScriptHostTests.cpp
        TARGETS eacp-webview-bridge)

# The Linux WebView's engine protocol: every command and event through its
# frame encoding, the frame reader against a split and a corrupt stream, and
# RemoteEngine over a socketpair with the test playing the helper. No WebKit,
# no GTK and no display, so it runs on every Linux lane.
if (TARGET eacp-webkit-protocol)
    nano_add_executable(WebEngineProtocolTests
            SOURCES WebEngineProtocolTests-Linux.cpp
            TARGETS eacp-webkit-protocol)
endif ()

if (NOT EACP_HAS_WEBVIEW)
    return ()
endif ()

# Pure-logic suites: Range header resolution, the file provider, the async
# bridge and the page-message sender rule. They link eacp-webview but never
# construct a WebView, so they build wherever the library does.
set(webview_test_sources
        AsyncBridgeTests.cpp
        FileProviderTests.cpp
        MessageOriginPolicyTests.cpp
        StreamingRangeTests.cpp)

# The drag-out drop source that streams onFileDragMoved / onFileDragEnded
# through SHDoDragDrop's modal loop, and the WebView's answer to a routed file
# drag (FileDrag-Windows.h). The cursor reader is injected, so the COM verdict
# logic and the pixel mappings test without a live drag or window.
if (WIN32)
    list(APPEND webview_test_sources FileDragTests-Windows.cpp)
endif ()

# The rest drive a real WebView, so the whole module needs the NSApplication /
# runloop bootstrap from eacp-webview-test-main rather than nano_add_executable's
# bare main(). That target only exists on the platforms where the in-process
# WebView test harness is built (Apple-not-iOS, Windows, Linux); elsewhere the module
# is just the pure-logic suites above.
#
#   StreamingPumpTests      the live streaming pump
#   WebViewCallTests        the C++ -> page call path
#   CommandDispatchTests    page -> C++ dispatch: per-command execution mode
#                           (main vs worker thread) and async Completer handlers
#   MessageOriginTests      page -> C++ dispatch refusing senders outside
#                           Options::trustedOrigins, framework handlers included
#   WindowDragTests         window-drag.js classification (installWindowDragSupport
#                           in WebView-Shared.cpp injects it on both desktop
#                           backends; WebKit-specific assertions guard themselves
#                           per-platform inside the file)
#   WindowControlTests      same deal for window-controls.js (see
#                           installWindowControlSupport): caption-button
#                           classification and the <html> attributes the shim keeps
#   RenderToImageAsyncTests View::renderToImageAsync folding the page's pixels
#                           into the composited image, awaited with waitFor
#   OffscreenAnimationTests Options::driveOffscreenAnimation keeping an rAF loop
#                           advancing off-screen, read back out of the page
#   SnapshotDeadlineTests   detail::withSnapshotDeadline, which is what makes
#                           takeSnapshot's callback unconditional. Builds no
#                           WebView, but it does need the runloop the bootstrap
#                           brings up, so it lives here rather than above
#   UserAgentTests          Options::userAgent read back from the page, and
#                           Options::loadDeclinedPopupsInline deciding whether a
#                           declined window.open replaces the host document
#   ContentProcessTerminationTests
#                           the page coming back after its content process is
#                           killed, through KillContentProcess-<platform>;
#                           Apple and Windows only
#   BridgedWebViewWindowTests
#                           the app shell's api reached from the page through
#                           its bridge, and its window showing its view
#   PopupWindowsTests       window.open popups given windows of their own and
#                           released when they close
#
# The WPE backend adds WpeFrameTests-Linux.cpp, its frame conversion and the
# GLib pump. UserAgentTests' popup cases and RenderToImageAsyncTests'
# painted-view case guard themselves. The GTK backend's helper needs an X11
# display even for a WebView in no window, so its WebViewTests run under Xvfb
# (still headless: eacp-webview-test-main forces it) and fail without one.
if (TARGET eacp-webview-test-main)
    list(APPEND webview_test_sources
            BridgedWebViewWindowTests.cpp
            CommandDispatchTests.cpp
            OffscreenAnimationTests.cpp
            PopupWindowsTests.cpp
            RenderToImageAsyncTests.cpp
            SnapshotDeadlineTests.cpp
            StreamingPumpTests.cpp
            UserAgentTests.cpp
            WebViewAffordanceTests.cpp
            WebViewCallTests.cpp
            WindowControlTests.cpp
            WindowDragTests.cpp)

    list(APPEND webview_test_sources MessageOriginTests.cpp)

    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "wpe")
        list(APPEND webview_test_sources WpeFrameTests-Linux.cpp)

        # It includes glib.h, whose macros would leak into the rest of a
        # unity batch, as the backend's own GObject sources are kept out.
        set_source_files_properties(WpeFrameTests-Linux.cpp
                PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    endif ()

    # Unhandled-key forwarding (key-events.js + the native verdict queue).
    # Synthesizing the key NSEvents is AppKit-specific; the WebView2 backend
    # keeps no native event stash, so its counterpart carries the key identity
    # in the verdict message and drives the path with DOM-dispatched events
    # instead of OS key injection (see the file headers).
    if (APPLE)
        list(APPEND webview_test_sources
                ContentProcessTerminationTests.cpp
                KeyForwardingTests.mm
                KillContentProcess-Apple.mm)
    endif ()

    if (WIN32)
        list(APPEND webview_test_sources
                ContentProcessTerminationTests.cpp
                KeyForwardingTests-Windows.cpp
                KillContentProcess-Windows.cpp)
    endif ()

    add_executable(WebViewTests ${webview_test_sources})
    target_link_libraries(WebViewTests PRIVATE
            eacp-webview
            eacp-webview-test-main)

    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "wpe")
        target_link_libraries(WebViewTests PRIVATE eacp-wpe)
    endif ()

    # KillContentProcess-Windows.cpp reaches the CoreWebView2 behind the view.
    if (WIN32)
        find_package(WebView2 REQUIRED)
        target_link_libraries(WebViewTests PRIVATE WebView2::WebView2)
    endif ()
    nano_discover_tests(WebViewTests)

    # Every WebViewTests group needs an X server on the GTK backend, so all of
    # them carry the webview-x11 label that CI's Xvfb step selects and its
    # other steps exclude, and take the display lock: the helper reads the
    # root's RESOURCE_MANAGER, which the X11 suite rewrites.
    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "gtk")
        set(webview_tests_display_file
                "${CMAKE_CURRENT_BINARY_DIR}/WebViewTestsDisplay.cmake")

        file(WRITE "${webview_tests_display_file}"
                "set_tests_properties(\${WebViewTests_TESTS} PROPERTIES\n"
                "        LABELS webview-x11\n"
                "        RESOURCE_LOCK eacp-linux-display)\n")

        set_property(DIRECTORY APPEND PROPERTY
                TEST_INCLUDE_FILES "${webview_tests_display_file}")
    endif ()

    # The WebKitGTK backend's own cases: the helper embedded in a real X11
    # window, its crash, unhandled-key forwarding and the window's scale. Its
    # own binary with a main that is not headless, under the display lock;
    # without an X server every case skips.
    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "gtk" AND NOT CMAKE_CROSSCOMPILING)
        nano_add_executable(WebViewGtkTests
                NO_MAIN
                SOURCES WebViewGtkTests-Linux.cpp
                TARGETS eacp-webview eacp-x11)

        include(FindPkgConfig)
        pkg_check_modules(EACP_WEBVIEW_XTEST IMPORTED_TARGET xcb-xtest)

        if (EACP_WEBVIEW_XTEST_FOUND)
            target_link_libraries(WebViewGtkTests PRIVATE PkgConfig::EACP_WEBVIEW_XTEST)
            target_compile_definitions(WebViewGtkTests PRIVATE EACP_HAS_XTEST=1)
        endif ()

        set(webview_gtk_lock_file
                "${CMAKE_CURRENT_BINARY_DIR}/WebViewGtkSerialisation.cmake")

        file(WRITE "${webview_gtk_lock_file}"
                "set_tests_properties(WebViewGtk PROPERTIES\n"
                "        LABELS webview-x11\n"
                "        RESOURCE_LOCK eacp-linux-display)\n")

        set_property(DIRECTORY APPEND PROPERTY
                TEST_INCLUDE_FILES "${webview_gtk_lock_file}")
    endif ()

    # The page on screen (WebViewSurface-Linux.cpp): its own binary because
    # eacp-webview-test-main forces headless, which on Linux is no window
    # system at all. Its cases open windows, so the group takes the lock the
    # Present and X11 groups take.
    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "wpe" AND NOT CMAKE_CROSSCOMPILING)
        nano_add_executable(WebViewPresentTests
                NO_MAIN
                SOURCES WebViewPresentTests-Linux.cpp
                TARGETS eacp-webview eacp-gpu)

        set(webview_present_lock_file
                "${CMAKE_CURRENT_BINARY_DIR}/WebViewPresentSerialisation.cmake")

        file(WRITE "${webview_present_lock_file}"
                "set_tests_properties(WebViewPresent PROPERTIES\n"
                "        RESOURCE_LOCK eacp-linux-display)\n")

        set_property(DIRECTORY APPEND PROPERTY
                TEST_INCLUDE_FILES "${webview_present_lock_file}")
    endif ()
else ()
    nano_add_executable(WebViewTests
            SOURCES ${webview_test_sources}
            TARGETS eacp-webview)
endif ()
