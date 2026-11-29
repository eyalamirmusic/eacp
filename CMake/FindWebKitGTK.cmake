# WebKitGTK 4.1 (GTK 3, libsoup 3), the web engine the Linux WebView's helper
# process is to run (plan.md): webkit2gtk-4.1, whose pkg-config file brings
# GTK 3, libsoup 3 and JavaScriptCore with it. 2.40 is the floor because the
# engine evaluates scripts through webkit_web_view_evaluate_javascript. Soft,
# like FindWPE: it sets EACP_WEBKITGTK_FOUND and leaves deciding whether a
# missing engine is an error to the caller. On Debian/Ubuntu the package is
# libwebkit2gtk-4.1-dev.

set(EACP_WEBKITGTK_FOUND OFF)

if (TARGET eacp-webkitgtk)
    set(EACP_WEBKITGTK_FOUND ON)
    return ()
endif ()

find_package(PkgConfig ${EACP_FIND_QUIET})

if (NOT PKG_CONFIG_FOUND)
    return ()
endif ()

pkg_check_modules(EACP_WEBKITGTK ${EACP_FIND_QUIET} IMPORTED_TARGET GLOBAL
        webkit2gtk-4.1>=2.40)

if (NOT EACP_WEBKITGTK_FOUND)
    set(EACP_WEBKITGTK_FOUND OFF)
    return ()
endif ()

add_library(eacp-webkitgtk INTERFACE)
target_link_libraries(eacp-webkitgtk INTERFACE PkgConfig::EACP_WEBKITGTK)
set(EACP_WEBKITGTK_FOUND ON)
