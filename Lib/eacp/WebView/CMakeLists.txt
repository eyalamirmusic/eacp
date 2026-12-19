include(FetchContent)

add_library(eacp-webview-bridge STATIC)

target_link_libraries(eacp-webview-bridge PUBLIC
        eacp-core eacp-network-rpc ResEmbed Miro)

target_sources(eacp-webview-bridge PRIVATE
        WebView/Bridge.cpp
        WebView/JsStringLiteral.cpp
        WebView/ScriptHost.cpp
        WebView/StateBridge.cpp)

res_embed_add(eacp-webview-bridge
        FILES     WebView/Resources/bridge-shim.js
        NAMESPACE EacpWebViewBridge
        CATEGORY  EacpWebView)

set_default_target_setting(eacp-webview-bridge)
eacp_enable_unity_build(eacp-webview-bridge)
add_ide_sources(eacp-webview-bridge)

if (LINUX)
    add_library(eacp-webkit-protocol STATIC)

    target_link_libraries(eacp-webkit-protocol PUBLIC eacp-core Miro)

    target_sources(eacp-webkit-protocol PRIVATE
            WebView/Engine/Protocol.cpp
            WebView/Engine/RemoteEngine-Linux.cpp)

    set_default_target_setting(eacp-webkit-protocol)
    eacp_enable_unity_build(eacp-webkit-protocol)
    add_ide_sources(eacp-webkit-protocol)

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

        res_embed_add(eacp-webkit-engine-gtk
                FILES     WebView/Resources/hide-frame-message-handlers.js
                NAMESPACE EacpWebKitEngine
                CATEGORY  EacpWebKitEngine)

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

res_embed_add(eacp-webview
        FILES     WebView/Resources/window-drag.js
                  WebView/Resources/window-controls.js
                  WebView/Resources/key-events.js
                  WebView/Resources/offscreen-animation.js
                  WebView/Resources/call-js.js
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
        res_embed_add(eacp-webview
                FILES     WebView/Resources/set-zoom.js
                NAMESPACE EacpWebViewIOS
                CATEGORY  EacpWebView)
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

    res_embed_add(eacp-webview
            FILES     WebView/Resources/message-handler.js
            NAMESPACE EacpWebViewWindows
            CATEGORY  EacpWebView)
elseif (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "gtk")
    target_sources(eacp-webview PRIVATE
            WebView/GtkBackend-Linux.cpp
            WebView/WebView-Linux.cpp)
    target_link_libraries(eacp-webview PRIVATE eacp-webkit-protocol)

    add_dependencies(eacp-webview eacp-webkit-helper)
    set_source_files_properties(WebView/GtkBackend-Linux.cpp PROPERTIES
            COMPILE_DEFINITIONS
            "EACP_WEBKIT_HELPER_BUILD_PATH=\"$<TARGET_FILE:eacp-webkit-helper>\"")

    target_link_options(eacp-webview INTERFACE
            "LINKER:--undefined=eacpWebViewLinuxPrefersX11")
elseif (LINUX)
    set(eacp_webview_gobject_sources
            WebView/Engine/WebKitEngine-Linux.cpp
            WebView/GLibPump-Linux.cpp
            WebView/WpeBackend-Linux.cpp
            WebView/WpeFrame-Linux.cpp
            WebView/WpePlatform-Linux.cpp)

    target_sources(eacp-webview PRIVATE
            ${eacp_webview_gobject_sources}
            WebView/Engine/InProcessEngine-Linux.cpp
            WebView/WebView-Linux.cpp
            WebView/WebViewSurface-Linux.cpp)
    target_link_libraries(eacp-webview PRIVATE eacp-wpe eacp-gpu eacp-webkit-protocol)

    target_compile_definitions(eacp-webview PRIVATE EACP_WEBKIT_WPE=1)

    res_embed_add(eacp-webview
            FILES     WebView/Resources/hide-frame-message-handlers.js
            NAMESPACE EacpWebKitEngine
            CATEGORY  EacpWebKitEngine)

    set_source_files_properties(${eacp_webview_gobject_sources}
            PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
endif ()

set_default_target_setting(eacp-webview)
eacp_enable_unity_build(eacp-webview)
add_ide_sources(eacp-webview)

if (NOT CMAKE_CROSSCOMPILING)
    add_library(eacp-webview-codegen OBJECT
            Codegen/HooksFormat.cpp
            Codegen/Register.cpp)
    target_link_libraries(eacp-webview-codegen PUBLIC Miro)
    target_include_directories(eacp-webview-codegen PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../)
    res_embed_add(eacp-webview-codegen
            FILES     Codegen/Templates/hooks-header.ts
                      Codegen/Templates/hooks-empty.ts
                      Codegen/Templates/hooks-imports.ts
                      Codegen/Templates/keyed-store.ts
                      Codegen/Templates/bridge-store.ts
                      Codegen/Templates/native-event.ts
            NAMESPACE EacpWebViewCodegen
            CATEGORY  EacpWebViewCodegen)
    set_default_target_setting(eacp-webview-codegen)
endif ()

add_subdirectory(Test)
