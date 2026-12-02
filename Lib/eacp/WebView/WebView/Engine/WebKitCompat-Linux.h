#pragma once

// The differences between the two WebKit APIs WebKitEngine-Linux.cpp is built
// against: WPE WebKit 2.0, which shares the 2022 API with WebKitGTK 6.0, and
// WebKitGTK 4.1 (GTK 3, libsoup 3). Everything else in the engine is the same
// call on both. The build defines exactly one of EACP_WEBKIT_WPE and
// EACP_WEBKIT_GTK on that one source.

#if defined(EACP_WEBKIT_WPE) == defined(EACP_WEBKIT_GTK)
#error "Define exactly one of EACP_WEBKIT_WPE and EACP_WEBKIT_GTK"
#endif

#if defined(EACP_WEBKIT_WPE)
#include <wpe/webkit.h>
#else
#include <webkit2/webkit2.h>
#endif

#include <libsoup/soup.h>

#include "GLibUtils-Linux.h"

#include <string>

namespace eacp::Graphics::WebEngine::Compat
{
#if defined(EACP_WEBKIT_WPE)
using ScriptMessageArgument = JSCValue*;
using CreatedWebView = WebKitWebView*;
#else
using ScriptMessageArgument = WebKitJavascriptResult*;
using CreatedWebView = GtkWidget*;
#endif

inline JSCValue* scriptMessageValue(ScriptMessageArgument message)
{
#if defined(EACP_WEBKIT_WPE)
    return message;
#else
    return message != nullptr ? webkit_javascript_result_get_js_value(message)
                              : nullptr;
#endif
}

inline void registerMessageHandler(WebKitUserContentManager* manager,
                                   const char* name)
{
#if defined(EACP_WEBKIT_WPE)
    webkit_user_content_manager_register_script_message_handler(
        manager, name, nullptr);
#else
    webkit_user_content_manager_register_script_message_handler(manager, name);
#endif
}

inline void unregisterMessageHandler(WebKitUserContentManager* manager,
                                     const char* name)
{
#if defined(EACP_WEBKIT_WPE)
    webkit_user_content_manager_unregister_script_message_handler(
        manager, name, nullptr);
#else
    webkit_user_content_manager_unregister_script_message_handler(manager, name);
#endif
}

// Where a view's network state lives: its own WebKitNetworkSession in the
// 2022 API (the default one, or an ephemeral one), and in 4.1 nothing of the
// view's own, the web context carrying it and is-ephemeral asking for an
// in-memory data manager.
struct Session
{
#if defined(EACP_WEBKIT_WPE)
    detail::GObjectPtr<WebKitNetworkSession> network;
#endif
};

// The new view, holding a full reference. A GTK widget is created floating
// and sunk here, so the engine owns it the same way on both; the helper adds
// another reference when it puts the view in its plug.
inline WebKitWebView* createWebView(WebKitUserContentManager* contentManager,
                                    bool ephemeral,
                                    void* wpeDisplay,
                                    Session& session)
{
#if defined(EACP_WEBKIT_WPE)
    if (wpeDisplay == nullptr)
        return nullptr;

    if (ephemeral)
        session.network.reset(webkit_network_session_new_ephemeral());
    else
        session.network.reset(WEBKIT_NETWORK_SESSION(
            g_object_ref(webkit_network_session_get_default())));

    return WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
                                        "display",
                                        wpeDisplay,
                                        "user-content-manager",
                                        contentManager,
                                        "network-session",
                                        session.network.get(),
                                        nullptr));
#else
    (void) wpeDisplay;
    (void) session;

    auto* view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
                                              "user-content-manager",
                                              contentManager,
                                              "is-ephemeral",
                                              ephemeral ? TRUE : FALSE,
                                              nullptr));
    g_object_ref_sink(view);
    return view;
#endif
}

// What emits download-started for this view's downloads: its network session
// in the 2022 API, the default web context in 4.1. Both are shared between
// views, so the handler checks the download's view.
inline GObject* downloadSource(Session& session)
{
#if defined(EACP_WEBKIT_WPE)
    return G_OBJECT(session.network.get());
#else
    (void) session;
    return G_OBJECT(webkit_web_context_get_default());
#endif
}

// webkit_download_set_destination takes a path in the 2022 API and a file://
// URI in 4.1 (whose 2.54 also takes an absolute path), and
// webkit_download_get_destination answers in whichever form was set.
inline void setDownloadDestination(WebKitDownload* download, const std::string& path)
{
#if defined(EACP_WEBKIT_WPE)
    webkit_download_set_destination(download, path.c_str());
#else
    auto uri = detail::takeString(g_filename_to_uri(path.c_str(), nullptr, nullptr));
    webkit_download_set_destination(download, uri.c_str());
#endif
}

inline std::string downloadDestination(WebKitDownload* download)
{
    auto destination = detail::safeString(webkit_download_get_destination(download));

    if (!destination.starts_with("file:"))
        return destination;

    return detail::takeString(
        g_filename_from_uri(destination.c_str(), nullptr, nullptr));
}

inline void setClearBackground(WebKitWebView* view)
{
#if defined(EACP_WEBKIT_WPE)
    auto clear = WebKitColor {0.0, 0.0, 0.0, 0.0};
    webkit_web_view_set_background_color(view, &clear);
#else
    auto clear = GdkRGBA {0.0, 0.0, 0.0, 0.0};
    webkit_web_view_set_background_color(view, &clear);
#endif
}

// Keyboard focus is the surface's business under WPE (WpeViewHost) and the
// widget's under GTK.
inline void focusView(WebKitWebView* view)
{
#if defined(EACP_WEBKIT_WPE)
    (void) view;
#else
    gtk_widget_grab_focus(GTK_WIDGET(view));
#endif
}

// context-menu lost its GdkEvent argument in the 2022 API. The handler only
// needs the menu. GTK pops up whatever menu a handler returning FALSE leaves,
// even an empty one, so there the handler also claims the event.
#if defined(EACP_WEBKIT_WPE)
inline gboolean emptyContextMenu(WebKitWebView*,
                                 WebKitContextMenu* menu,
                                 WebKitHitTestResult*,
                                 gpointer)
{
    webkit_context_menu_remove_all(menu);
    return FALSE;
}
#else
inline gboolean emptyContextMenu(WebKitWebView*,
                                 WebKitContextMenu* menu,
                                 GdkEvent*,
                                 WebKitHitTestResult*,
                                 gpointer)
{
    webkit_context_menu_remove_all(menu);
    return TRUE;
}
#endif
} // namespace eacp::Graphics::WebEngine::Compat
