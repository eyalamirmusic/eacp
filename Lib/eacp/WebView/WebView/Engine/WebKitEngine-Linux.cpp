#include "WebKitEngine-Linux.h"

#include "GLibUtils-Linux.h"
#include "WebKitCompat-Linux.h"

#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace eacp::Graphics::WebEngine
{
namespace
{
using detail::GObjectPtr;
using detail::safeString;
using detail::takeString;

// What the Apple backend makes of a script's result: a string as itself, a
// number as its decimal form, nothing for undefined and null, and anything
// else as JSON.
std::string scriptResultString(JSCValue* value)
{
    if (value == nullptr || jsc_value_is_undefined(value)
        || jsc_value_is_null(value))
        return {};

    if (jsc_value_is_string(value) || jsc_value_is_number(value)
        || jsc_value_is_boolean(value))
        return takeString(jsc_value_to_string(value));

    return takeString(jsc_value_to_json(value, 0));
}

// A posted string arrives as itself and an object or array as JSON; a bare
// scalar arrives empty, as on the other backends.
std::string messageBody(JSCValue* value)
{
    if (value == nullptr)
        return {};

    if (jsc_value_is_string(value))
        return takeString(jsc_value_to_string(value));

    if (jsc_value_is_object(value) || jsc_value_is_array(value))
        return takeString(jsc_value_to_json(value, 0));

    return {};
}

std::string schemeOf(std::string_view url)
{
    auto colon = url.find(':');

    if (colon == std::string_view::npos)
        return {};

    return Strings::toLower(url.substr(0, colon));
}

// Schemes WebKit loads itself, which no view registers and no navigation to
// hands to the system.
bool isWebScheme(std::string_view scheme)
{
    static const auto webSchemes = std::set<std::string, std::less<>> {
        "about", "blob", "data", "file", "http", "https", "javascript", "ws", "wss"};

    return webSchemes.contains(scheme);
}

Vector<HeaderField> requestHeaders(WebKitURISchemeRequest* request)
{
    auto fields = Vector<HeaderField> {};
    auto* headers = webkit_uri_scheme_request_get_http_headers(request);

    if (headers == nullptr)
        return fields;

    auto iter = SoupMessageHeadersIter {};
    soup_message_headers_iter_init(&iter, headers);

    const char* name = nullptr;
    const char* value = nullptr;

    while (soup_message_headers_iter_next(&iter, &name, &value))
        fields.add({safeString(name), safeString(value)});

    return fields;
}

void failRequest(WebKitURISchemeRequest* request, const std::string& message)
{
    auto* error =
        g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, message.c_str());
    webkit_uri_scheme_request_finish_error(request, error);
    g_error_free(error);
}

// --- The body stream a scheme response reads from -----------------------------
//
// A GInputStream the front fills frame by frame: WebKit's reads take what is
// buffered, wait (asynchronously) when nothing is, and ask for the next frame
// each time they drain the buffer, so a large streamed resource never sits in
// memory whole and never blocks the main context.

struct ChunkStreamState
{
    std::string buffered;
    std::size_t readOffset = 0;
    bool ended = false;
    bool failed = false;
    bool awaitingData = false;
    std::string error;

    GTask* pendingRead = nullptr;
    void* pendingBuffer = nullptr;
    gsize pendingCount = 0;
    GCancellable* pendingCancellable = nullptr;
    gulong cancelHandler = 0;

    std::function<void()> onWanted = [] {};
    std::function<void()> onClosed = [] {};

    std::size_t available() const { return buffered.size() - readOffset; }
};

struct EacpChunkStream
{
    GInputStream parent;
    ChunkStreamState* state;
};

gpointer chunkStreamParentClass = nullptr;

ChunkStreamState& chunkStateOf(gpointer stream)
{
    return *reinterpret_cast<EacpChunkStream*>(stream)->state;
}

constexpr auto compactThreshold = std::size_t {1024 * 1024};

gssize takeBuffered(ChunkStreamState& state, void* buffer, gsize count)
{
    auto length = std::min<std::size_t>(count, state.available());
    std::memcpy(buffer, state.buffered.data() + state.readOffset, length);
    state.readOffset += length;

    if (state.readOffset == state.buffered.size())
    {
        state.buffered.clear();
        state.readOffset = 0;
    }
    else if (state.readOffset > compactThreshold)
    {
        state.buffered.erase(0, state.readOffset);
        state.readOffset = 0;
    }

    return (gssize) length;
}

bool canAnswerRead(const ChunkStreamState& state)
{
    return state.available() > 0 || state.ended || state.failed;
}

void askForMore(ChunkStreamState& state)
{
    if (canAnswerRead(state) || state.awaitingData)
        return;

    state.awaitingData = true;
    state.onWanted();
}

void returnRead(ChunkStreamState& state, GTask* task, void* buffer, gsize count)
{
    if (state.available() > 0)
        g_task_return_int(task, takeBuffered(state, buffer, count));
    else if (state.failed)
        g_task_return_new_error(
            task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", state.error.c_str());
    else
        g_task_return_int(task, 0);

    g_object_unref(task);
}

void disconnectCancel(ChunkStreamState& state)
{
    if (state.cancelHandler != 0 && state.pendingCancellable != nullptr)
        g_cancellable_disconnect(state.pendingCancellable, state.cancelHandler);

    state.cancelHandler = 0;
    state.pendingCancellable = nullptr;
}

GTask* takePendingRead(ChunkStreamState& state, void*& buffer, gsize& count)
{
    disconnectCancel(state);
    buffer = std::exchange(state.pendingBuffer, nullptr);
    count = std::exchange(state.pendingCount, 0);
    return std::exchange(state.pendingRead, nullptr);
}

void completePendingRead(ChunkStreamState& state)
{
    if (state.pendingRead == nullptr || !canAnswerRead(state))
        return;

    void* buffer = nullptr;
    auto count = gsize {0};
    auto* task = takePendingRead(state, buffer, count);

    returnRead(state, task, buffer, count);
    askForMore(state);
}

// The cancellable's handler may not disconnect itself, so the cancelled read
// is answered from an idle instead.
gboolean answerCancelledRead(gpointer stream)
{
    auto& state = chunkStateOf(stream);

    if (state.pendingRead == nullptr || state.pendingCancellable == nullptr
        || !g_cancellable_is_cancelled(state.pendingCancellable))
        return G_SOURCE_REMOVE;

    void* buffer = nullptr;
    auto count = gsize {0};
    auto* task = takePendingRead(state, buffer, count);

    g_task_return_new_error(
        task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "The read was cancelled");
    g_object_unref(task);
    return G_SOURCE_REMOVE;
}

void chunkStreamReadCancelled(GCancellable*, gpointer stream)
{
    g_idle_add_full(G_PRIORITY_DEFAULT,
                    answerCancelledRead,
                    g_object_ref(stream),
                    g_object_unref);
}

void chunkStreamReadAsync(GInputStream* stream,
                          void* buffer,
                          gsize count,
                          int,
                          GCancellable* cancellable,
                          GAsyncReadyCallback callback,
                          gpointer userData)
{
    auto& state = chunkStateOf(stream);
    auto* task = g_task_new(stream, cancellable, callback, userData);

    if (g_task_return_error_if_cancelled(task))
    {
        g_object_unref(task);
        return;
    }

    if (canAnswerRead(state))
    {
        returnRead(state, task, buffer, count);
        askForMore(state);
        return;
    }

    state.pendingRead = task;
    state.pendingBuffer = buffer;
    state.pendingCount = count;

    // The task holds the cancellable for as long as it is pending, which is
    // as long as this borrowed pointer is kept.
    if (cancellable != nullptr)
    {
        state.pendingCancellable = cancellable;
        state.cancelHandler = g_cancellable_connect(
            cancellable, G_CALLBACK(chunkStreamReadCancelled), stream, nullptr);
    }

    askForMore(state);
}

gssize chunkStreamReadFinish(GInputStream*, GAsyncResult* result, GError** error)
{
    return g_task_propagate_int(G_TASK(result), error);
}

gssize chunkStreamRead(
    GInputStream* stream, void* buffer, gsize count, GCancellable*, GError** error)
{
    auto& state = chunkStateOf(stream);

    if (state.available() > 0)
    {
        auto taken = takeBuffered(state, buffer, count);
        askForMore(state);
        return taken;
    }

    if (state.failed)
    {
        g_set_error_literal(
            error, G_IO_ERROR, G_IO_ERROR_FAILED, state.error.c_str());
        return -1;
    }

    if (state.ended)
        return 0;

    askForMore(state);
    g_set_error_literal(
        error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK, "No data has arrived yet");
    return -1;
}

void markClosed(gpointer stream)
{
    auto closed = std::exchange(chunkStateOf(stream).onClosed, [] {});
    closed();
}

gboolean chunkStreamClose(GInputStream* stream, GCancellable*, GError**)
{
    markClosed(stream);
    return TRUE;
}

// GInputStream's own close_async runs close_fn on a worker thread; this
// stream's state belongs to the main context, so it closes in place.
void chunkStreamCloseAsync(GInputStream* stream,
                           int,
                           GCancellable* cancellable,
                           GAsyncReadyCallback callback,
                           gpointer userData)
{
    auto* task = g_task_new(stream, cancellable, callback, userData);
    markClosed(stream);
    g_task_return_boolean(task, TRUE);
    g_object_unref(task);
}

gboolean chunkStreamCloseFinish(GInputStream*, GAsyncResult* result, GError** error)
{
    return g_task_propagate_boolean(G_TASK(result), error);
}

void chunkStreamFinalize(GObject* object)
{
    delete std::exchange(reinterpret_cast<EacpChunkStream*>(object)->state, nullptr);

    G_OBJECT_CLASS(chunkStreamParentClass)->finalize(object);
}

void chunkStreamClassInit(gpointer klass, gpointer)
{
    chunkStreamParentClass = g_type_class_peek_parent(klass);

    G_OBJECT_CLASS(klass)->finalize = chunkStreamFinalize;

    auto* streamClass = G_INPUT_STREAM_CLASS(klass);
    streamClass->read_fn = chunkStreamRead;
    streamClass->read_async = chunkStreamReadAsync;
    streamClass->read_finish = chunkStreamReadFinish;
    streamClass->close_fn = chunkStreamClose;
    streamClass->close_async = chunkStreamCloseAsync;
    streamClass->close_finish = chunkStreamCloseFinish;
}

void chunkStreamInit(GTypeInstance* instance, gpointer)
{
    reinterpret_cast<EacpChunkStream*>(instance)->state = new ChunkStreamState {};
}

GType chunkStreamType()
{
    static const auto type = detail::registerType(G_TYPE_INPUT_STREAM,
                                                  "EacpWebKitChunkStream",
                                                  (guint) sizeof(GInputStreamClass),
                                                  chunkStreamClassInit,
                                                  (guint) sizeof(EacpChunkStream),
                                                  chunkStreamInit);
    return type;
}

// --- Custom schemes ---------------------------------------------------------
//
// A scheme is registered once per process on the default web context, which
// every view shares; each request is routed to the engine of the view that
// made it.

using SchemeRoute = std::function<void(WebKitURISchemeRequest*)>;

struct SchemeRegistry
{
    std::set<std::string> registered;
    std::unordered_map<WebKitWebView*, SchemeRoute> routes;
};

SchemeRegistry& schemeRegistry()
{
    static auto* registry = new SchemeRegistry {};
    return *registry;
}

void routeSchemeRequest(WebKitURISchemeRequest* request, gpointer)
{
    auto& routes = schemeRegistry().routes;
    auto found = routes.find(webkit_uri_scheme_request_get_web_view(request));

    if (found == routes.end())
    {
        failRequest(request, "No web view serves this request");
        return;
    }

    found->second(request);
}

void ensureSchemeRegistered(const std::string& scheme)
{
    if (isWebScheme(scheme) || !schemeRegistry().registered.insert(scheme).second)
        return;

    auto* context = webkit_web_context_get_default();
    webkit_web_context_register_uri_scheme(
        context, scheme.c_str(), routeSchemeRequest, nullptr, nullptr);

    auto* security = webkit_web_context_get_security_manager(context);
    webkit_security_manager_register_uri_scheme_as_secure(security, scheme.c_str());
    webkit_security_manager_register_uri_scheme_as_cors_enabled(security,
                                                                scheme.c_str());
}

std::string uniqueDownloadPath(const std::string& suggestedName)
{
    auto directory = FilePath::downloadsDirectory();

    if (directory.str().empty())
        return {};

    Files::createDirectories(directory);

    auto name = Files::legalFileName(suggestedName);

    if (name.empty())
        name = "download";

    return Files::nonexistentSibling(directory / name).str();
}

std::string terminationReason(WebKitWebProcessTerminationReason reason)
{
    switch (reason)
    {
        case WEBKIT_WEB_PROCESS_CRASHED:
            return "the web process crashed";
        case WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT:
            return "the web process exceeded its memory limit";
        default:
            return "the web process was terminated";
    }
}

#if defined(EACP_WEBKIT_GTK)
cairo_status_t
    appendPng(void* closure, const unsigned char* data, unsigned int length)
{
    auto& bytes = static_cast<Body*>(closure)->getVector();
    bytes.insert(bytes.end(), data, data + length);
    return CAIRO_STATUS_SUCCESS;
}
#endif
} // namespace

struct WebKitEngine::Impl : std::enable_shared_from_this<Impl>
{
    struct MessageRoute
    {
        Impl* impl = nullptr;
        std::string name;
    };

    struct AsyncRoute
    {
        std::weak_ptr<Impl> owner;
        RequestId id = 0;
    };

    struct PendingScheme
    {
        GObjectPtr<WebKitURISchemeRequest> request;

        // Not a reference: the response owns the stream, and the stream's
        // close (always reached, from its dispose at the latest) erases this
        // entry, so the pointer is valid for as long as the entry exists.
        GInputStream* stream = nullptr;
        bool responded = false;
    };

    struct Download
    {
        GObjectPtr<WebKitDownload> download;
        bool failed = false;
    };

    Impl(const CreateView& settings, Environment environment, EventSink sinkToUse)
        : sink(std::move(sinkToUse))
        , transparentBackground(settings.transparentBackground)
        , promptForMediaCapture(settings.promptForMediaCapture)
    {
        for (auto& scheme: settings.schemes)
            schemes.insert(Strings::toLower(scheme));

        contentManager.reset(webkit_user_content_manager_new());
        hideMessageHandlersFromFrames();
        webView.reset(Compat::createWebView(contentManager.get(),
                                            settings.ephemeralSession,
                                            environment.wpeDisplay,
                                            session));

        if (webView == nullptr)
            return;

        applySettings(settings);

        for (auto& scheme: schemes)
            ensureSchemeRegistered(scheme);

        schemeRegistry().routes[webView.get()] =
            [this](WebKitURISchemeRequest* request) { schemeRequested(request); };

        connectSignals(settings);
    }

    ~Impl()
    {
        if (webView != nullptr)
            schemeRegistry().routes.erase(webView.get());

        if (downloadSource != nullptr)
            g_signal_handlers_disconnect_by_data(downloadSource, this);

        for (auto& [_, entry]: downloads)
            g_signal_handlers_disconnect_by_data(entry.download.get(), this);

        for (auto& [_, pending]: pendingSchemes)
            abandon(pending);

        for (auto& [name, handler]: messageRoutes)
        {
            g_signal_handler_disconnect(contentManager.get(), handler);
            Compat::unregisterMessageHandler(contentManager.get(), name.c_str());
        }

        if (webView != nullptr)
        {
            g_signal_handlers_disconnect_by_data(
                webkit_web_view_get_back_forward_list(webView.get()), this);
            g_signal_handlers_disconnect_by_data(webView.get(), this);
        }
    }

    // WebKit's GLib API names no frame for a script message, so the front
    // takes every message for the top document's. Frames get no handlers at
    // all instead, before any of their own script runs: what WebView2 does,
    // and what keeps a foreign frame from posting as the page. window.webkit
    // itself cannot be replaced, but messageHandlers is a getter on its
    // prototype, which is the frame's own: deleted there, a frame has no way
    // back to it short of a parent of the same origin's realm.
    void hideMessageHandlersFromFrames()
    {
        constexpr auto source =
            "if (window !== window.top && window.webkit) {"
            "  try {"
            "    delete Object.getPrototypeOf(window.webkit).messageHandlers;"
            "    Object.defineProperty(window.webkit, 'messageHandlers',"
            "                          {value: undefined, configurable: false});"
            "  } catch (e) {}"
            "}";

        auto* script =
            webkit_user_script_new(source,
                                   WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
                                   WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START,
                                   nullptr,
                                   nullptr);

        webkit_user_content_manager_add_script(contentManager.get(), script);
        webkit_user_script_unref(script);
    }

    void applySettings(const CreateView& settings)
    {
        auto* webSettings = webkit_web_view_get_settings(webView.get());
        webkit_settings_set_enable_developer_extras(webSettings,
                                                    settings.debugConsole);
        webkit_settings_set_enable_media_stream(webSettings, TRUE);

        if (!settings.userAgent.empty())
            webkit_settings_set_user_agent(webSettings, settings.userAgent.c_str());

        if (settings.transparentBackground)
            Compat::setClearBackground(webView.get());
    }

    void connectSignals(const CreateView& settings)
    {
        auto* view = webView.get();
        g_signal_connect(view, "load-changed", G_CALLBACK(onLoadChanged), this);
        g_signal_connect(view, "load-failed", G_CALLBACK(onLoadFailed), this);
        g_signal_connect(view, "notify::title", G_CALLBACK(onTitleNotify), this);
        g_signal_connect(view, "notify::uri", G_CALLBACK(onStateNotify), this);
        g_signal_connect(
            view, "notify::is-loading", G_CALLBACK(onStateNotify), this);
        g_signal_connect(view, "decide-policy", G_CALLBACK(onDecidePolicy), this);
        g_signal_connect(view, "create", G_CALLBACK(onCreate), this);
        g_signal_connect(view, "close", G_CALLBACK(onClose), this);
        g_signal_connect(view,
                         "web-process-terminated",
                         G_CALLBACK(onWebProcessTerminated),
                         this);
        g_signal_connect(
            view, "permission-request", G_CALLBACK(onPermissionRequest), this);
        g_signal_connect(webkit_web_view_get_back_forward_list(view),
                         "changed",
                         G_CALLBACK(onBackForwardChanged),
                         this);

        if (!settings.defaultContextMenu)
            g_signal_connect(
                view, "context-menu", G_CALLBACK(Compat::emptyContextMenu), nullptr);

        downloadSource = Compat::downloadSource(session);

        if (downloadSource != nullptr)
            g_signal_connect(downloadSource,
                             "download-started",
                             G_CALLBACK(onDownloadStarted),
                             this);
    }

    void emit(Event event) { sink(std::move(event)); }

    std::string currentURL() const
    {
        return safeString(webkit_web_view_get_uri(webView.get()));
    }

    // --- Commands -------------------------------------------------------------

    void handle(const CreateView&) {}
    void handle(const Shutdown&) {}

    // The surface's, which the helper acts on before the engine sees them.
    void handle(const EmbedInto&) {}
    void handle(const SetViewSize&) {}
    void handle(const SetScale&) {}

    void handle(const LoadURL& command)
    {
        webkit_web_view_load_uri(webView.get(), command.url.c_str());
    }

    void handle(const LoadHTML& command)
    {
        webkit_web_view_load_html(webView.get(),
                                  command.html.c_str(),
                                  command.baseURL.empty() ? nullptr
                                                          : command.baseURL.c_str());
    }

    void handle(const GoBack&) { webkit_web_view_go_back(webView.get()); }
    void handle(const GoForward&) { webkit_web_view_go_forward(webView.get()); }
    void handle(const Reload&) { webkit_web_view_reload(webView.get()); }
    void handle(const StopLoading&) { webkit_web_view_stop_loading(webView.get()); }

    void handle(const EvaluateScript& command)
    {
        auto wantsResult = command.id != 0;

        webkit_web_view_evaluate_javascript(
            webView.get(),
            command.script.c_str(),
            (gssize) command.script.size(),
            nullptr,
            nullptr,
            nullptr,
            wantsResult ? scriptEvaluated : nullptr,
            wantsResult ? new AsyncRoute {weak_from_this(), command.id} : nullptr);
    }

    void handle(const AddUserScript& command)
    {
        auto injectionTime = command.atDocumentStart
                                 ? WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START
                                 : WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END;

        auto* script = webkit_user_script_new(command.source.c_str(),
                                              WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
                                              injectionTime,
                                              nullptr,
                                              nullptr);

        webkit_user_content_manager_add_script(contentManager.get(), script);
        webkit_user_script_unref(script);
    }

    void handle(const AddMessageHandler& command)
    {
        auto& name = command.name;

        if (messageRoutes.contains(name))
            return;

        Compat::registerMessageHandler(contentManager.get(), name.c_str());

        auto signal = "script-message-received::" + name;
        auto handler = g_signal_connect_data(
            contentManager.get(),
            signal.c_str(),
            G_CALLBACK(onScriptMessage),
            new MessageRoute {this, name},
            [](gpointer data, GClosure*)
            { delete static_cast<MessageRoute*>(data); },
            GConnectFlags {});

        messageRoutes[name] = handler;
    }

    void handle(const RemoveMessageHandler& command)
    {
        auto found = messageRoutes.find(command.name);

        if (found == messageRoutes.end())
            return;

        g_signal_handler_disconnect(contentManager.get(), found->second);
        Compat::unregisterMessageHandler(contentManager.get(), command.name.c_str());
        messageRoutes.erase(found);
    }

    void handle(const SetZoom& command)
    {
        webkit_web_view_set_zoom_level(webView.get(), command.level);
    }

    void handle(const TakeSnapshot& command)
    {
#if defined(EACP_WEBKIT_GTK)
        auto options = transparentBackground
                           ? WEBKIT_SNAPSHOT_OPTIONS_TRANSPARENT_BACKGROUND
                           : WEBKIT_SNAPSHOT_OPTIONS_NONE;

        webkit_web_view_get_snapshot(webView.get(),
                                     WEBKIT_SNAPSHOT_REGION_VISIBLE,
                                     options,
                                     nullptr,
                                     snapshotTaken,
                                     new AsyncRoute {weak_from_this(), command.id});
#else
        emit(SnapshotResult {
            command.id, "WPE snapshots are taken by its surface", {}});
#endif
    }

    void handle(const FocusContent& command)
    {
        if (command.focused)
            Compat::focusView(webView.get());
    }

    void handle(const SchemeResponseHead& command)
    {
        auto* pending = findScheme(command.id);

        if (pending == nullptr || pending->responded)
            return;

        auto* stream = G_INPUT_STREAM(g_object_new(chunkStreamType(), nullptr));
        auto& state = chunkStateOf(stream);
        auto id = command.id;
        state.onWanted = [this, id] { emit(SchemeDataWanted {id}); };
        state.onClosed = [this, id] { schemeStreamClosed(id); };

        auto* response =
            webkit_uri_scheme_response_new(stream, command.contentLength);
        g_object_unref(stream);

        webkit_uri_scheme_response_set_status(
            response, (guint) command.statusCode, nullptr);

        if (!command.mimeType.empty())
            webkit_uri_scheme_response_set_content_type(response,
                                                        command.mimeType.c_str());

        if (!command.headers.empty())
        {
            auto* headers = soup_message_headers_new(SOUP_MESSAGE_HEADERS_RESPONSE);

            for (auto& field: command.headers)
                soup_message_headers_append(
                    headers, field.name.c_str(), field.value.c_str());

            webkit_uri_scheme_response_set_http_headers(response, headers);
        }

        pending->stream = stream;
        pending->responded = true;

        // The request may be gone already, in which case the stream is
        // dropped and closed inside this call and the entry erased with it:
        // nothing touches `pending` after it.
        auto request = GObjectPtr<WebKitURISchemeRequest> {
            WEBKIT_URI_SCHEME_REQUEST(g_object_ref(pending->request.get()))};
        webkit_uri_scheme_request_finish_with_response(request.get(), response);
        g_object_unref(response);
    }

    void handle(const SchemeResponseData& command)
    {
        auto* pending = findScheme(command.id);

        if (pending == nullptr || pending->stream == nullptr)
            return;

        auto& state = chunkStateOf(pending->stream);
        state.buffered.append(reinterpret_cast<const char*>(command.body.data()),
                              (std::size_t) command.body.size());
        state.awaitingData = false;
        completePendingRead(state);
    }

    void handle(const SchemeResponseEnd& command)
    {
        auto* pending = findScheme(command.id);

        if (pending == nullptr)
            return;

        if (pending->stream == nullptr)
        {
            finishWithError(command.id, "The response ended before its head");
            return;
        }

        auto& state = chunkStateOf(pending->stream);
        state.ended = true;
        completePendingRead(state);
    }

    void handle(const SchemeResponseFail& command)
    {
        auto* pending = findScheme(command.id);

        if (pending == nullptr)
            return;

        if (pending->stream == nullptr)
        {
            finishWithError(command.id, command.error);
            return;
        }

        auto& state = chunkStateOf(pending->stream);
        state.failed = true;
        state.error = command.error.empty() ? "The resource failed" : command.error;
        completePendingRead(state);
    }

    // --- Schemes --------------------------------------------------------------

    void schemeRequested(WebKitURISchemeRequest* request)
    {
        auto scheme = Strings::toLower(
            safeString(webkit_uri_scheme_request_get_scheme(request)));

        if (!schemes.contains(scheme))
        {
            failRequest(request, "This web view serves no " + scheme + " scheme");
            return;
        }

        auto id = nextRequestId++;
        auto& pending = pendingSchemes[id];
        pending.request.reset(WEBKIT_URI_SCHEME_REQUEST(g_object_ref(request)));

        emit(SchemeRequest {
            id,
            safeString(webkit_uri_scheme_request_get_uri(request)),
            safeString(webkit_uri_scheme_request_get_http_method(request)),
            requestHeaders(request)});
    }

    PendingScheme* findScheme(RequestId id)
    {
        auto found = pendingSchemes.find(id);
        return found != pendingSchemes.end() ? &found->second : nullptr;
    }

    void finishWithError(RequestId id, const std::string& message)
    {
        auto found = pendingSchemes.find(id);

        if (found == pendingSchemes.end())
            return;

        auto request = std::move(found->second.request);
        pendingSchemes.erase(found);
        failRequest(request.get(),
                    message.empty() ? "The resource failed" : message);
    }

    void schemeStreamClosed(RequestId id)
    {
        auto found = pendingSchemes.find(id);

        if (found == pendingSchemes.end())
            return;

        auto& state = chunkStateOf(found->second.stream);
        auto complete = state.ended || state.failed;
        pendingSchemes.erase(found);

        if (!complete)
            emit(SchemeRequestCancelled {id});
    }

    // The engine is going: whatever WebKit still reads from fails, and nothing
    // calls back into this object.
    static void abandon(PendingScheme& pending)
    {
        if (!pending.responded)
        {
            failRequest(pending.request.get(), "The web view was destroyed");
            return;
        }

        auto& state = chunkStateOf(pending.stream);
        state.onWanted = [] {};
        state.onClosed = [] {};

        if (!state.ended && !state.failed)
        {
            state.failed = true;
            state.error = "The web view was destroyed";
        }

        completePendingRead(state);
    }

    // --- Signals --------------------------------------------------------------

    void emitState()
    {
        auto state = NavigationStateChanged {
            currentURL(),
            safeString(webkit_web_view_get_title(webView.get())),
            webkit_web_view_can_go_back(webView.get()) != FALSE,
            webkit_web_view_can_go_forward(webView.get()) != FALSE,
            webkit_web_view_is_loading(webView.get()) != FALSE};

        if (state == lastState)
            return;

        lastState = state;
        emit(std::move(state));
    }

    static void onLoadChanged(WebKitWebView*, WebKitLoadEvent event, gpointer data)
    {
        auto& impl = *static_cast<Impl*>(data);
        auto url = impl.currentURL();

        impl.emitState();

        if (event == WEBKIT_LOAD_STARTED)
        {
            impl.navigationFailed = false;
            impl.emit(NavigationStarted {url});
        }
        else if (event == WEBKIT_LOAD_FINISHED && !impl.navigationFailed)
        {
            impl.emit(NavigationFinished {url});
        }
    }

    static gboolean onLoadFailed(WebKitWebView*,
                                 WebKitLoadEvent,
                                 gchar* failingURL,
                                 GError* error,
                                 gpointer data)
    {
        auto& impl = *static_cast<Impl*>(data);
        impl.navigationFailed = true;

        auto message =
            error != nullptr ? safeString(error->message) : std::string {};

        impl.emit(NavigationFailed {safeString(failingURL),
                                    message.empty() ? "Unknown error" : message});
        return FALSE;
    }

    static void onTitleNotify(GObject*, GParamSpec*, gpointer data)
    {
        auto& impl = *static_cast<Impl*>(data);
        impl.emitState();
        impl.emit(TitleChanged {
            safeString(webkit_web_view_get_title(impl.webView.get()))});
    }

    static void onStateNotify(GObject*, GParamSpec*, gpointer data)
    {
        static_cast<Impl*>(data)->emitState();
    }

    static void onBackForwardChanged(WebKitBackForwardList*,
                                     gpointer,
                                     gpointer,
                                     gpointer data)
    {
        static_cast<Impl*>(data)->emitState();
    }

    bool isExternalURL(const std::string& url) const
    {
        auto scheme = schemeOf(url);
        return !scheme.empty() && !isWebScheme(scheme) && !schemes.contains(scheme);
    }

    static gboolean onDecidePolicy(WebKitWebView*,
                                   WebKitPolicyDecision* decision,
                                   WebKitPolicyDecisionType type,
                                   gpointer data)
    {
        auto& impl = *static_cast<Impl*>(data);

        if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE)
        {
            auto* response = WEBKIT_RESPONSE_POLICY_DECISION(decision);

            if (webkit_response_policy_decision_is_mime_type_supported(response))
                return FALSE;

            webkit_policy_decision_download(decision);
            return TRUE;
        }

        if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION)
            return FALSE;

        auto* action = webkit_navigation_policy_decision_get_navigation_action(
            WEBKIT_NAVIGATION_POLICY_DECISION(decision));
        auto url = safeString(webkit_uri_request_get_uri(
            webkit_navigation_action_get_request(action)));

        if (!impl.isExternalURL(url))
            return FALSE;

        webkit_policy_decision_ignore(decision);
        impl.emit(ExternalURLRequested {url});
        return TRUE;
    }

    // Declined here and answered by the front, which may load the URL in a
    // WebView of its own: the engine cannot wait for the front's verdict
    // across a pipe, and WebKit wants the new view back synchronously.
    static Compat::CreatedWebView
        onCreate(WebKitWebView*, WebKitNavigationAction* action, gpointer data)
    {
        auto* request = webkit_navigation_action_get_request(action);
        static_cast<Impl*>(data)->emit(
            PopupRequested {safeString(webkit_uri_request_get_uri(request))});
        return nullptr;
    }

    static void onClose(WebKitWebView*, gpointer data)
    {
        static_cast<Impl*>(data)->emit(CloseRequested {});
    }

    static void onWebProcessTerminated(WebKitWebView*,
                                       WebKitWebProcessTerminationReason reason,
                                       gpointer data)
    {
        static_cast<Impl*>(data)->emit(
            WebProcessTerminated {terminationReason(reason)});
    }

    static gboolean onPermissionRequest(WebKitWebView*,
                                        WebKitPermissionRequest* request,
                                        gpointer data)
    {
        auto& impl = *static_cast<Impl*>(data);

        if (!WEBKIT_IS_USER_MEDIA_PERMISSION_REQUEST(request)
            || impl.promptForMediaCapture)
            return FALSE;

        webkit_permission_request_allow(request);
        return TRUE;
    }

    static void onScriptMessage(WebKitUserContentManager*,
                                Compat::ScriptMessageArgument message,
                                gpointer data)
    {
        auto* route = static_cast<MessageRoute*>(data);
        auto& impl = *route->impl;

        impl.emit(ScriptMessage {route->name,
                                 messageBody(Compat::scriptMessageValue(message)),
                                 impl.currentURL()});
    }

    static void scriptEvaluated(GObject* source, GAsyncResult* result, gpointer data)
    {
        auto route = std::unique_ptr<AsyncRoute> {static_cast<AsyncRoute*>(data)};
        GError* error = nullptr;
        auto value =
            GObjectPtr<JSCValue> {webkit_web_view_evaluate_javascript_finish(
                WEBKIT_WEB_VIEW(source), result, &error)};

        auto reply = ScriptResult {route->id, {}, {}};

        if (error == nullptr)
        {
            reply.result = scriptResultString(value.get());
        }
        else
        {
            auto failure = safeString(error->message);
            g_error_free(error);
            reply.error = failure.empty() ? "Unknown error" : failure;
        }

        if (auto impl = route->owner.lock())
            impl->emit(std::move(reply));
    }

#if defined(EACP_WEBKIT_GTK)
    static void snapshotTaken(GObject* source, GAsyncResult* result, gpointer data)
    {
        auto route = std::unique_ptr<AsyncRoute> {static_cast<AsyncRoute*>(data)};
        GError* error = nullptr;
        auto* surface = webkit_web_view_get_snapshot_finish(
            WEBKIT_WEB_VIEW(source), result, &error);

        auto reply = SnapshotResult {route->id, {}, {}};

        if (surface == nullptr)
        {
            reply.error = error != nullptr ? safeString(error->message)
                                           : std::string {"The snapshot failed"};

            if (error != nullptr)
                g_error_free(error);
        }
        else
        {
            if (cairo_surface_write_to_png_stream(surface, appendPng, &reply.body)
                != CAIRO_STATUS_SUCCESS)
            {
                reply.body.clear();
                reply.error = "The snapshot could not be encoded";
            }

            cairo_surface_destroy(surface);
        }

        if (auto impl = route->owner.lock())
            impl->emit(std::move(reply));
    }
#endif

    static void onDownloadStarted(GObject*, WebKitDownload* download, gpointer data)
    {
        auto& impl = *static_cast<Impl*>(data);

        if (webkit_download_get_web_view(download) != impl.webView.get())
            return;

        impl.downloads[download] = Download {
            GObjectPtr<WebKitDownload> {WEBKIT_DOWNLOAD(g_object_ref(download))}};

        g_signal_connect(
            download, "decide-destination", G_CALLBACK(onDecideDestination), &impl);
        g_signal_connect(download, "failed", G_CALLBACK(onDownloadFailed), &impl);
        g_signal_connect(
            download, "finished", G_CALLBACK(onDownloadFinished), &impl);
    }

    static gboolean
        onDecideDestination(WebKitDownload* download, gchar* suggestedName, gpointer)
    {
        auto path = uniqueDownloadPath(safeString(suggestedName));

        if (path.empty())
        {
            webkit_download_cancel(download);
            return TRUE;
        }

        Compat::setDownloadDestination(download, path);
        return TRUE;
    }

    static void
        onDownloadFailed(WebKitDownload* download, GError* error, gpointer data)
    {
        auto& impl = *static_cast<Impl*>(data);
        auto found = impl.downloads.find(download);

        if (found != impl.downloads.end())
            found->second.failed = true;

        auto message =
            error != nullptr ? safeString(error->message) : std::string {};
        impl.emit(
            DownloadFailed {message.empty() ? "The download failed" : message});
    }

    // Emitted after "failed" too, so a failed download is reported once.
    static void onDownloadFinished(WebKitDownload* download, gpointer data)
    {
        auto& impl = *static_cast<Impl*>(data);
        auto found = impl.downloads.find(download);

        if (found == impl.downloads.end())
            return;

        auto failed = found->second.failed;
        auto path = Compat::downloadDestination(download);

        g_signal_handlers_disconnect_by_data(download, &impl);
        impl.downloads.erase(found);

        if (!failed)
            impl.emit(DownloadFinished {path});
    }

    EventSink sink;
    bool transparentBackground = false;
    bool promptForMediaCapture = false;
    bool navigationFailed = false;
    std::unordered_set<std::string> schemes;
    GObjectPtr<WebKitUserContentManager> contentManager;
    Compat::Session session;
    GObjectPtr<WebKitWebView> webView;
    GObject* downloadSource = nullptr;
    NavigationStateChanged lastState;
    RequestId nextRequestId = 1;
    std::unordered_map<RequestId, PendingScheme> pendingSchemes;
    std::unordered_map<WebKitDownload*, Download> downloads;
    std::unordered_map<std::string, gulong> messageRoutes;
};

WebKitEngine::WebKitEngine(const CreateView& settings,
                           Environment environment,
                           EventSink sink)
    : impl(std::make_shared<Impl>(settings, environment, std::move(sink)))
{
}

WebKitEngine::~WebKitEngine() = default;

bool WebKitEngine::isValid() const
{
    return impl->webView != nullptr;
}

void WebKitEngine::run(Command command)
{
    if (!isValid())
        return;

    std::visit([this](const auto& alternative) { impl->handle(alternative); },
               command);
}

void* WebKitEngine::webKitWebView() const
{
    return impl->webView.get();
}
} // namespace eacp::Graphics::WebEngine
