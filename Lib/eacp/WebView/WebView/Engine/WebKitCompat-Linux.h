#pragma once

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

struct Session
{
#if defined(EACP_WEBKIT_WPE)
    detail::GObjectPtr<WebKitNetworkSession> network;
#endif
};

// The caller owns a full reference, on GTK too (the floating one is sunk).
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

// Emits download-started for every view sharing it; check the download's view.
inline GObject* downloadSource(Session& session)
{
#if defined(EACP_WEBKIT_WPE)
    return G_OBJECT(session.network.get());
#else
    (void) session;
    return G_OBJECT(webkit_web_context_get_default());
#endif
}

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

inline void focusView(WebKitWebView* view)
{
#if defined(EACP_WEBKIT_WPE)
    (void) view;
#else
    gtk_widget_grab_focus(GTK_WIDGET(view));
#endif
}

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
