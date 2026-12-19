# The WebView demos, in the example gallery under WebView
# (Apps/Gallery/Gallery.cmake): `Gallery --demo Browser` runs one directly.
#
# On Linux the GTK backend makes every program linking eacp-webview prefer X11
# (Docs/Linux.md, "WebView"); X11 has a demo keep that preference, which the
# launcher and every other demo withdraw so that they stay on Wayland.

eacp_add_demo(SimpleView X11
        SOURCES SimpleView/Main.cpp
        LINKS eacp-webview
        DISPLAY_NAME "Simple View App"
        BUNDLE_ID "com.eacp.simpleview"
        DESCRIPTION "MDN's window.open page in a WebView, each popup in a window of its own.")

# Its address bar is a TextInput, part of the platform 2D tier.
if (EACP_HAS_CONTEXT)
    set(browser_sources Browser/Main.cpp Browser/KillContentProcess.h)
    set(browser_links eacp-webview)

    # Debug > Kill Content Process, one implementation per platform. iOS builds
    # the Apple one but shows no menu bar, so nothing calls it there.
    if (APPLE)
        list(APPEND browser_sources Browser/KillContentProcess-Apple.mm)
        list(APPEND browser_links "-framework WebKit")
    elseif (WIN32)
        find_package(WebView2 REQUIRED)
        list(APPEND browser_sources Browser/KillContentProcess-Windows.cpp)
        list(APPEND browser_links WebView2::WebView2)
    endif ()

    # One PNG drives both icons: ICON is the standalone executable's at-rest
    # .icns/.ico, and res_embed_add embeds the same file so Main.cpp can decode
    # it into WindowOptions::altTabIcon (the Alt-Tab override).
    eacp_add_demo(Browser X11
            SOURCES ${browser_sources}
            LINKS ${browser_links}
            ICON "${CMAKE_CURRENT_SOURCE_DIR}/Browser/AltTabIcon.png"
            DISPLAY_NAME "Browser"
            BUNDLE_ID "com.eacp.browser"
            DESCRIPTION "A minimal browser: an address bar, a WebView and a Debug menu.")

    eacp_demo_target(browser_target Browser)
    res_embed_add(${browser_target}
            FILES     Browser/AltTabIcon.png
            NAMESPACE BrowserIcon
            CATEGORY  BrowserIcon)
endif ()

eacp_add_demo(FancyWindow X11
        SOURCES FancyWindow/Main.cpp
        LINKS eacp-webview
        DISPLAY_NAME "Fancy Window App"
        BUNDLE_ID "com.eacp.fancywindow"
        DESCRIPTION "A frameless window whose title bar and caption buttons are page CSS.")

eacp_demo_target(fancy_window_target FancyWindow)
res_embed_add(${fancy_window_target}
        FILES     FancyWindow/Resources/page.html
                  FancyWindow/Resources/page.js
        NAMESPACE FancyWindowPageResources
        CATEGORY  FancyWindowPage)

# navigator.mediaDevices.getUserMedia from the WebView needs both grants.
eacp_add_demo(WebViewCamera X11
        SOURCES WebViewCamera/Main.cpp
        LINKS eacp-webview
        DISPLAY_NAME "WebView Camera"
        BUNDLE_ID "com.eacp.webviewcamera"
        PLIST NSCameraUsageDescription "Demos use the camera to show live capture."
              NSMicrophoneUsageDescription "Demos record audio from the microphone."
        DESCRIPTION "getUserMedia in a WebView: the camera previewed, the microphone metered.")

eacp_demo_target(webview_camera_target WebViewCamera)
res_embed_add(${webview_camera_target}
        FILES     WebViewCamera/Resources/page.html
                  WebViewCamera/Resources/page.js
        NAMESPACE WebViewCameraPageResources
        CATEGORY  WebViewCameraPage)

eacp_add_demo(EmbeddedPopups X11
        SOURCES EmbeddedPopups/Main.cpp
        LINKS eacp-webview
        DISPLAY_NAME "Embedded Popups"
        BUNDLE_ID "com.eacp.embeddedpopups"
        DESCRIPTION "An embedded page whose window.open popups open native child windows.")

eacp_demo_target(embedded_popups_target EmbeddedPopups)
eacp_webview_add_vite(${embedded_popups_target}
        SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/EmbeddedPopups/web
        NAMESPACE EmbeddedPopupsResources
        CATEGORY EmbeddedPopupsApp)

eacp_add_demo(WebViewDragOut X11
        SOURCES WebViewDragOut/Main.cpp
        LINKS eacp-webview
        DISPLAY_NAME "WebView Drag Out"
        BUNDLE_ID "com.eacp.webviewdragout"
        DESCRIPTION "Files dragged out of a WebView page onto the desktop or another app.")

# No package.json under web/ -> eacp_webview_add_vite embeds the prebuilt
# dist/ as-is. The same category is read back from C++ (ResEmbed::get) to
# materialise the draggable files to disk.
eacp_demo_target(drag_out_target WebViewDragOut)
eacp_webview_add_vite(${drag_out_target}
        SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/WebViewDragOut/web
        NAMESPACE WebViewDragOutResources
        CATEGORY DragOutApp)

# Options::userAgent and Options::loadDeclinedPopupsInline, tested by one page.
# Its buttons are drawn through a Context with a Font, the platform 2D tier.
if (EACP_HAS_CONTEXT)
    eacp_add_demo(UserAgent X11
            SOURCES UserAgent/Main.cpp
            LINKS eacp-webview
            DISPLAY_NAME "User Agent"
            BUNDLE_ID "com.eacp.useragent"
            DESCRIPTION "A custom user agent, and what a declined popup does to the page.")

    eacp_demo_target(user_agent_target UserAgent)
    res_embed_add(${user_agent_target}
            FILES     UserAgent/Resources/page.html
                      UserAgent/Resources/page.js
            NAMESPACE UserAgentPageResources
            CATEGORY  UserAgentPage)
endif ()

# The demos whose page is a Vite project build it with node at build time, and
# their configure looks node up as REQUIRED, so they are added only where it is
# installed.
find_program(EACP_WEBVIEW_APPS_NODE node)

if (NOT EACP_WEBVIEW_APPS_NODE)
    message(STATUS
            "WebView: node not found, so the Vite demos (WebViewEmbed, "
            "WebViewReactAnim, WebViewTodo, WebViewSubApi, WebViewSubApiReact, "
            "WebViewToggle) are skipped")
    return()
endif ()

# Each of these is two calls: eacp_add_webview_app(<Demo> LIBRARY_ONLY ...)
# builds <Demo>_app (the schema codegen, the vite build, the embedded page and
# App.h's include path), which the demo and the app's tests link.
eacp_add_webview_app(WebViewEmbed LIBRARY_ONLY
        APP_HEADER  WebViewEmbed/App.h
        API         WebViewEmbedDemo::Api::ParametersApi
        API_HEADER  WebViewEmbed/Types.h
        WEB_DIR     ${CMAKE_CURRENT_SOURCE_DIR}/WebViewEmbed/web
        NAMESPACE   WebViewEmbedResources
        CATEGORY    WebViewEmbedApp
        REACT)

eacp_add_demo(WebViewEmbed X11
        SOURCES WebViewEmbed/Main.cpp
        LINKS WebViewEmbed_app
        DISPLAY_NAME "WebView Embed"
        BUNDLE_ID "com.eacp.webviewembed"
        DESCRIPTION "A React page driving a C++ parameters API through generated hooks.")

eacp_add_webview_app(WebViewReactAnim LIBRARY_ONLY
        APP_HEADER  WebViewReactAnim/App.h
        API         WebViewReactAnimDemo::Api::Clock
        API_HEADER  WebViewReactAnim/Types.h
        WEB_DIR     ${CMAKE_CURRENT_SOURCE_DIR}/WebViewReactAnim/web
        NAMESPACE   WebViewReactAnimResources
        CATEGORY    ReactAnimApp)

eacp_add_demo(WebViewReactAnim X11
        SOURCES WebViewReactAnim/Main.cpp
        LINKS WebViewReactAnim_app
        DISPLAY_NAME "WebView React Anim"
        BUNDLE_ID "com.eacp.webviewreactanim"
        DESCRIPTION "A React shader canvas animated by ticks a C++ clock publishes.")

# The same app packaged as a runtime-loaded plugin (PLUGIN mode demo), outside
# the gallery. It shares the demo's web/ dir and API, so both generate
# identical files into web/src/generated; the dependency edges below serialize
# the duplicated generation steps so they never write those files concurrently
# (codegen emits) and the plugin's vite build never runs before schema.ts
# exists (it's emitted by whichever codegen runs first).
eacp_add_webview_app(WebViewReactAnimPlugin PLUGIN
        SOURCES     WebViewReactAnim/PluginMain.cpp
        API         WebViewReactAnimDemo::Api::Clock
        API_HEADER  WebViewReactAnim/Types.h
        WEB_DIR     ${CMAKE_CURRENT_SOURCE_DIR}/WebViewReactAnim/web
        NAMESPACE   WebViewReactAnimPluginResources
        CATEGORY    ReactAnimApp)

if (TARGET WebViewReactAnimPluginSchema_Codegen)
    add_dependencies(WebViewReactAnimPluginSchema_Codegen
            WebViewReactAnimSchema_Codegen)
endif ()
add_dependencies(WebViewReactAnimPlugin WebViewReactAnim_app)

eacp_add_webview_app(WebViewTodo LIBRARY_ONLY
        APP_HEADER  WebViewTodo/App.h
        API         WebViewTodoDemo::Api::TodosApi
        API_HEADER  WebViewTodo/Types.h
        WEB_DIR     ${CMAKE_CURRENT_SOURCE_DIR}/WebViewTodo/web
        NAMESPACE   WebViewTodoResources
        CATEGORY    TodoApp
        REACT)

eacp_add_demo(WebViewTodo X11
        SOURCES WebViewTodo/Main.cpp
        LINKS WebViewTodo_app
        DISPLAY_NAME "WebView Todo"
        BUNDLE_ID "com.eacp.webviewtodo"
        DESCRIPTION "A React todo list whose state lives in a C++ API, with keyed hooks.")

# Its own binary directory, not WebViewTodo/, which an iOS WebViewTodo app
# would collide with; the same for the tests below.
add_subdirectory(WebViewTodo/Tests WebViewTodoTests)

# Codegen runs against the INNER api, so the TS client is written with `greet`
# / `ticks` at the ROOT — exactly what a client generated for a standalone
# product looks like. The app then mounts that api NESTED at runtime (App.h
# binds Api::RootApi), so the wire names gain a prefix the client knows nothing
# about. That mismatch is the thing under test.
eacp_add_webview_app(WebViewSubApi LIBRARY_ONLY
        APP_HEADER  WebViewSubApi/App.h
        API         WebViewSubApiDemo::Api::GreeterApi
        API_HEADER  WebViewSubApi/Types.h
        WEB_DIR     ${CMAKE_CURRENT_SOURCE_DIR}/WebViewSubApi/web
        NAMESPACE   WebViewSubApiResources
        CATEGORY    SubApiApp)

eacp_add_demo(WebViewSubApi X11
        SOURCES WebViewSubApi/Main.cpp
        LINKS WebViewSubApi_app
        DISPLAY_NAME "WebView Sub-API"
        BUNDLE_ID "com.eacp.webviewsubapi"
        DESCRIPTION "A generated TS client calling an API mounted under a prefix.")

add_subdirectory(WebViewSubApi/Tests WebViewSubApiTests)

# As in WebViewSubApi, codegen runs against the INNER api, so the TS client is
# written with `getCounter` / `counter` at the ROOT while the app mounts that
# api NESTED (App.h binds Api::RootApi). REACT is what this fixture adds on
# top: the generated hooks module is what sets up the client's subscriptions,
# so the ordering between configureBridge and module evaluation becomes eacp's
# problem rather than the page's.
eacp_add_webview_app(WebViewSubApiReact LIBRARY_ONLY
        APP_HEADER  WebViewSubApiReact/App.h
        API         WebViewSubApiReactDemo::Api::CounterApi
        API_HEADER  WebViewSubApiReact/Types.h
        WEB_DIR     ${CMAKE_CURRENT_SOURCE_DIR}/WebViewSubApiReact/web
        NAMESPACE   WebViewSubApiReactResources
        CATEGORY    SubApiReactApp
        REACT)

eacp_add_demo(WebViewSubApiReact X11
        SOURCES WebViewSubApiReact/Main.cpp
        LINKS WebViewSubApiReact_app
        DISPLAY_NAME "WebView Sub-API React"
        BUNDLE_ID "com.eacp.webviewsubapireact"
        DESCRIPTION "Generated React hooks reaching a nested API through a prefix.")

add_subdirectory(WebViewSubApiReact/Tests WebViewSubApiReactTests)

# Its toolbar button and status line are drawn through a Context with a Font,
# the platform 2D tier.
if (EACP_HAS_CONTEXT)
    eacp_add_webview_app(WebViewToggle LIBRARY_ONLY
            APP_HEADER  WebViewToggle/App.h
            API         WebViewToggleDemo::Api::PanelApi
            API_HEADER  WebViewToggle/Types.h
            WEB_DIR     ${CMAKE_CURRENT_SOURCE_DIR}/WebViewToggle/web
            NAMESPACE   WebViewToggleResources
            CATEGORY    ToggleApp
            REACT)

    eacp_add_demo(WebViewToggle X11
            SOURCES WebViewToggle/Main.cpp
            LINKS WebViewToggle_app
            DISPLAY_NAME "WebView Toggle"
            BUNDLE_ID "com.eacp.webviewtoggle"
            DESCRIPTION "A WebView and its bridge created and destroyed by a native button.")

    add_subdirectory(WebViewToggle/Tests WebViewToggleTests)
endif ()
