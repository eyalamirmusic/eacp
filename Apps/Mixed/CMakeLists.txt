set(CMAKE_FOLDER Examples/Mixed)

# The demos mixing native views with the WebView, in the example gallery under
# Mixed (Apps/Gallery/Gallery.cmake): `Gallery --demo LayeredViews` runs one.
#
# On Linux the GTK WebView embeds over XEmbed, so linking eacp-webview pins the
# whole process to X11; there each demo here is an executable of its own, which
# leaves the gallery free to run on Wayland.
set(webview_standalone "")

if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "gtk")
    set(webview_standalone STANDALONE)
endif ()

# Its frame and labels are the retained shape and text layers, part of the
# platform 2D tier.
if (EACP_HAS_CONTEXT)
    eacp_add_demo(LayeredViews ${webview_standalone}
            SOURCES LayeredViews/Main.cpp
            LINKS eacp-gpu eacp-webview
            DESCRIPTION "Platform primitives, a GPU view and a WebView layered in one window.")
endif ()

# The live camera under the web view, so only where Camera builds.
if (EACP_HAS_CAPTURE)
    eacp_add_demo(MixedViews ${webview_standalone}
            SOURCES MixedViews/Main.cpp
            LINKS eacp-camera-view eacp-webview
            PLIST NSCameraUsageDescription "Demos use the camera to show live capture."
            DESCRIPTION "The live camera under a transparent WebView whose sliders drive it.")
endif ()

# The same lines of text in the system web view and in the component tier's
# TextRenderer, side by side at the same faces, sizes, weights and positions:
# the comparison the tier's text is judged against, and the place to look when
# it reads thinner or softer than the rest of the platform.
eacp_add_demo(TextBesideWebView ${webview_standalone}
        SOURCES TextBesideWebView/Main.cpp
        LINKS eacp-ui eacp-webview
        DESCRIPTION "The same text in the WebView and the component tier, side by side.")
