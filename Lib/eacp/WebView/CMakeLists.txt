include(FetchContent)

# The page bridge, over a ScriptHost rather than over a WebView: the shim, the
# wire format, the Miro command table and the EACP_STATE binders. It touches no
# native web runtime — no WebKit, no WebView2 — so a host that runs scripts
# against a document of its own links this alone and gets window.eacp:
#
#     target_link_libraries(myHost PUBLIC eacp-webview-bridge)
#
# eacp-webview links it publicly below, so a consumer of the platform web view
# sees no difference, and why it builds on every platform: nothing it links
# draws.
add_library(eacp-webview-bridge STATIC)

target_link_libraries(eacp-webview-bridge PUBLIC
        eacp-core eacp-network-rpc ResEmbed Miro)

target_sources(eacp-webview-bridge PRIVATE
        WebView/Bridge.cpp
        WebView/JsStringLiteral.cpp
        WebView/ScriptHost.cpp
        WebView/StateBridge.cpp)

# The bridge's own page script, embedded for
# ResEmbed::get("bridge-shim.js", "EacpWebView"). Its own NAMESPACE (the
# generated file names), the same CATEGORY as the platform shims below (the
# runtime key), so both halves register into one category and every existing
# lookup reads the same.
res_embed_add(eacp-webview-bridge
        FILES     WebView/Resources/bridge-shim.js
        NAMESPACE EacpWebViewBridge
        CATEGORY  EacpWebView)

set_default_target_setting(eacp-webview-bridge)
eacp_enable_unity_build(eacp-webview-bridge)
add_ide_sources(eacp-webview-bridge)

# The Linux WebView's engine layer, the part with no WebKit in it: the
# commands and events between the WebView front and a WebKit engine, their
# frame encoding, and the adapter that speaks them to a helper process over
# a socket. Built on every Linux lane, whether or not a WebKit is installed,
# so the protocol is tested where no WebView builds (WebEngineProtocolTests).
if (LINUX)
    add_library(eacp-webkit-protocol STATIC)

    target_link_libraries(eacp-webkit-protocol PUBLIC eacp-core Miro)

    target_sources(eacp-webkit-protocol PRIVATE
            WebView/Engine/Protocol.cpp
            WebView/Engine/RemoteEngine-Linux.cpp)

    set_default_target_setting(eacp-webkit-protocol)
    eacp_enable_unity_build(eacp-webkit-protocol)
    add_ide_sources(eacp-webkit-protocol)

    # The same WebKitEngine source the WPE backend runs in process, built
    # against WebKitGTK 4.1, and eacp-webkit-helper, the process it runs in
    # for the GTK backend: GTK and WebKitGTK are linked by the helper and by
    # nothing else, so no eacp library or app brings GTK into its process.
    # Built wherever webkit2gtk-4.1 is installed and EACP_BUILD_WEBVIEW is on,
    # whichever backend eacp-webview uses.
    if (EACP_BUILD_WEBVIEW)
        include(FindWebKitGTK)
    endif ()

    if (EACP_BUILD_WEBVIEW AND EACP_WEBKITGTK_FOUND)
        add_library(eacp-webkit-engine-gtk STATIC
                WebView/Engine/WebKitEngine-Linux.cpp)

        target_compile_definitions(eacp-webkit-engine-gtk PRIVATE EACP_WEBKIT_GTK=1)
        target_link_libraries(eacp-webkit-engine-gtk
                PUBLIC eacp-webkit-protocol
                PRIVATE eacp-webkitgtk)

        set_default_target_setting(eacp-webkit-engine-gtk)
        add_ide_sources(eacp-webkit-engine-gtk)

        add_executable(eacp-webkit-helper WebView/Engine/WebKitHelper-Linux.cpp)
        target_link_libraries(eacp-webkit-helper PRIVATE
                eacp-webkit-engine-gtk eacp-webkitgtk)
        set_default_target_setting(eacp-webkit-helper)
        add_ide_sources(eacp-webkit-helper)
    endif ()
endif ()

if (NOT EACP_HAS_WEBVIEW)
    return ()
endif ()

include(${CMAKE_CURRENT_LIST_DIR}/cmake/EacpWebViewGenerate.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/EacpWebViewVite.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/EacpWebViewBackend.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/EacpWebViewReact.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/EacpWebViewApp.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/EacpWebViewTest.cmake)

add_library(eacp-webview STATIC)

target_link_libraries(eacp-webview PUBLIC
        eacp-webview-bridge eacp-graphics eacp-network-rpc ResEmbed Miro)

# WKUIDelegate's public camera/mic permission selector is macOS 12+. When the
# macOS deployment target is older, opt into WebKit's private _WK SPI so
# getUserMedia still works on macOS 11. iOS uses a different SPI we don't
# implement here, so this is macOS-only.
#
# An unset deployment target counts as older: it means the consumer declared no
# floor, not that they raised one, and eacp's own floor is macOS 11. Requiring a
# value here used to disable the SPI silently in exactly that case, leaving
# getUserMedia on macOS 11 with no way to answer a permission request at all.
if (APPLE AND NOT IOS AND (NOT CMAKE_OSX_DEPLOYMENT_TARGET
        OR CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "12.0"))
    target_compile_definitions(eacp-webview PRIVATE
            EACP_WEBVIEW_PRIVATE_MEDIA_CAPTURE_SPI=1)
endif ()

target_sources(eacp-webview PRIVATE
        WebView/WebView-Shared.cpp
        WebView/DevServerProbe.cpp
        WebView/MenuHelpers.cpp
        WebView/MessageOrigin.cpp)

# Page-side scripts, embedded for ResEmbed::get("<name>.js", "EacpWebView").
res_embed_add(eacp-webview
        FILES     WebView/Resources/window-drag.js
                  WebView/Resources/window-controls.js
                  WebView/Resources/key-events.js
        NAMESPACE EacpWebView
        CATEGORY  EacpWebView)

if (APPLE)
    target_sources(eacp-webview PRIVATE
            WebView/WebView.mm)
    target_link_libraries(eacp-webview PRIVATE
            "-framework Foundation"
            "-framework WebKit")

    if (IOS)
        target_sources(eacp-webview PRIVATE
                WebView/Snapshot-iOS.mm
                WebView/WebViewPlatform-iOS.mm)
        target_link_libraries(eacp-webview PRIVATE
                "-framework UIKit")
    else ()
        target_sources(eacp-webview PRIVATE
                WebView/Snapshot-macOS.mm
                WebView/WebViewPlatform-macOS.mm)
        target_link_libraries(eacp-webview PRIVATE
                "-framework AppKit")
    endif ()
elseif (WIN32)
    target_sources(eacp-webview PRIVATE
            WebView/WebView-Windows.cpp
            WebView/FileDrag-Windows.cpp)

    find_package(WebView2 REQUIRED)

    target_link_libraries(eacp-webview PRIVATE
            WebView2::WebView2
            shlwapi)
elseif (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "gtk")
    # WebView-Linux.cpp is the engine-agnostic front; GtkBackend-Linux.cpp
    # makes its engine (a RemoteEngine speaking to eacp-webkit-helper) and its
    # surface (a NativeChildSurface the helper's GtkPlug embeds into). No GLib
    # here: that is all the helper's.
    target_sources(eacp-webview PRIVATE
            WebView/GtkBackend-Linux.cpp
            WebView/WebView-Linux.cpp)
    target_link_libraries(eacp-webview PRIVATE eacp-webkit-protocol)

    # The helper is found beside the module that runs the WebView, and in a
    # build tree where it was built, so a test or an example runs without
    # copying it anywhere.
    add_dependencies(eacp-webview eacp-webkit-helper)
    set_source_files_properties(WebView/GtkBackend-Linux.cpp PROPERTIES
            COMPILE_DEFINITIONS
            "EACP_WEBKIT_HELPER_BUILD_PATH=\"$<TARGET_FILE:eacp-webkit-helper>\"")

    # GtkBackend-Linux.cpp registers the X11 preference when the program
    # starts and nothing calls into it, so every link of eacp-webview keeps it.
    target_link_options(eacp-webview INTERFACE
            "LINKER:--undefined=eacpWebViewLinuxPrefersX11")
elseif (LINUX)
    # WebView-Linux.cpp is the engine-agnostic front; WpeBackend-Linux.cpp
    # makes its engine (InProcessEngine over WebKitEngine, built against WPE
    # here) and its surface.
    set(eacp_webview_gobject_sources
            WebView/Engine/WebKitEngine-Linux.cpp
            WebView/GLibPump-Linux.cpp
            WebView/WpeBackend-Linux.cpp
            WebView/WpeFrame-Linux.cpp
            WebView/WpePlatform-Linux.cpp)

    # The page reaches the screen through a GPUView child (WebViewSurface),
    # so the Vulkan swapchain stays the GPU module's alone.
    target_sources(eacp-webview PRIVATE
            ${eacp_webview_gobject_sources}
            WebView/Engine/InProcessEngine-Linux.cpp
            WebView/WebView-Linux.cpp
            WebView/WebViewSurface-Linux.cpp)
    target_link_libraries(eacp-webview PRIVATE eacp-wpe eacp-gpu eacp-webkit-protocol)

    # Which WebKit WebKitCompat-Linux.h compiles the engine against. A target
    # definition rather than a source property, because source properties are
    # per directory and eacp-webkit-engine-gtk builds the same file as GTK.
    target_compile_definitions(eacp-webview PRIVATE EACP_WEBKIT_WPE=1)

    # GLib's and WebKit's headers define macros and G_DEFINE_TYPE statics that
    # would leak into whatever shares a unity batch with them.
    set_source_files_properties(${eacp_webview_gobject_sources}
            PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
endif ()

set_default_target_setting(eacp-webview)
eacp_enable_unity_build(eacp-webview)
add_ide_sources(eacp-webview)

# Codegen-only object library — bundles the eacp events / hooks
# formatters and their static-init registration with Miro's format
# registry. Spliced into each app's ${TARGET}Schema_Codegen executable
# by eacp_add_webview_app, so the format registrations only run inside
# the build-time codegen tool, never in the shipping runtime.
#
# Skipped when cross-compiling — symmetric with MiroTypeExportMain.
if (NOT CMAKE_CROSSCOMPILING)
    add_library(eacp-webview-codegen OBJECT
            Codegen/HooksFormat.cpp
            Codegen/Register.cpp)
    target_link_libraries(eacp-webview-codegen PUBLIC Miro)
    # Needs the <eacp/...> include path for shared headers (e.g. Containers.h);
    # the eacp-core link deps (system frameworks) aren't wanted in this host tool.
    target_include_directories(eacp-webview-codegen PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../)
    set_default_target_setting(eacp-webview-codegen)
endif ()

# In-process test driver — links the app's MyApp into a NanoTest
# binary and drives the WebView directly. Self-gates to Apple-not-iOS,
# Windows and Linux; iOS is a no-op.
add_subdirectory(Test)
