# The demos mixing native views with the WebView, in the example gallery under
# Mixed (Apps/Gallery/Gallery.cmake): `Gallery --demo LayeredViews` runs one.
#
# On Linux the GTK WebView embeds over XEmbed, so linking eacp-webview makes
# the process prefer X11; X11 has each demo here keep that preference, which
# the launcher and every other demo withdraw so that they stay on Wayland.

# Its frame and labels are the retained shape and text layers, part of the
# platform 2D tier.
if (EACP_HAS_CONTEXT)
    eacp_add_demo(LayeredViews X11
            SOURCES LayeredViews/Main.cpp
            LINKS eacp-gpu eacp-webview
            DESCRIPTION "Platform primitives, a GPU view and a WebView layered in one window.")

    eacp_demo_target(layered_views_target LayeredViews)
    res_embed_add(${layered_views_target}
            FILES     LayeredViews/Resources/page.html
                      LayeredViews/Resources/page.js
            NAMESPACE LayeredViewsPageResources
            CATEGORY  LayeredViewsPage)
endif ()

# The live camera under the web view, so only where Camera builds, and not on
# Linux, where the page is an X11 window of its own that hides what is under it.
if (EACP_HAS_CAPTURE AND NOT LINUX)
    eacp_add_demo(MixedViews X11
            SOURCES MixedViews/Main.cpp
            LINKS eacp-camera-view eacp-webview
            PLIST NSCameraUsageDescription "Demos use the camera to show live capture."
            DESCRIPTION "The live camera under a transparent WebView whose sliders drive it.")

    eacp_demo_target(mixed_views_target MixedViews)
    res_embed_add(${mixed_views_target}
            FILES     MixedViews/Resources/page.html
                      MixedViews/Resources/page.js
            NAMESPACE MixedViewsPageResources
            CATEGORY  MixedViewsPage)
endif ()

# The same lines of text in the system web view and in the component tier's
# TextRenderer, side by side at the same faces, sizes, weights and positions:
# the comparison the tier's text is judged against, and the place to look when
# it reads thinner or softer than the rest of the platform.
eacp_add_demo(TextBesideWebView X11
        SOURCES TextBesideWebView/Main.cpp
        LINKS eacp-ui eacp-webview
        DESCRIPTION "The same text in the WebView and the component tier, side by side.")
