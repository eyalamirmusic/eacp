#include "WebView.h"

#include "MessageOrigin.h"
#include "StreamingRange.h"
#include "WebViewBackend-Linux.h"
#include "WebViewDetail.h"

#include <eacp/Core/App/App.h>
#include <eacp/Core/Threads/ThreadPool.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Graphics/Graphics/Keyboard-Linux.h>

#include <algorithm>
#include <memory>
#include <unordered_map>
#include <utility>

// The engine-agnostic Linux WebView: Options, the trustedOrigins check, the
// scheme providers (range reads included), popups and the bridge's message
// routing, over a WebEngine::Engine of commands and events. Which engine and
// which surface is the backend's business (WebViewBackend-Linux.h); nothing
// here calls WebKit.
namespace eacp::Graphics
{
namespace
{
constexpr auto schemeChunkSize = 256 * 1024;
constexpr auto maxSchemeFrame = 4 * 1024 * 1024;

std::string schemeOfURL(std::string_view url)
{
    auto end = url.find(':');

    if (end == std::string_view::npos)
        return {};

    return Strings::toLower(url.substr(0, end));
}

template <typename Map>
typename Map::mapped_type* findProvider(Map& providers, std::string_view scheme)
{
    for (auto& [name, provider]: providers)
        if (Strings::equalsCaseInsensitive(name, scheme))
            return &provider;

    return nullptr;
}

std::string requestHeader(const Vector<WebEngine::HeaderField>& headers,
                          std::string_view name)
{
    for (auto& field: headers)
        if (Strings::equalsCaseInsensitive(field.name, name))
            return field.value;

    return {};
}

// Content-Type travels as the head's mimeType.
Vector<WebEngine::HeaderField> responseHeaders(const StreamingResponsePlan& plan)
{
    auto fields = Vector<WebEngine::HeaderField> {};

    for (auto& [name, value]: plan.headers)
        if (!Strings::equalsCaseInsensitive(name, "Content-Type"))
            fields.add({name, value});

    return fields;
}

WebEngine::CreateView createViewFrom(const WebView::Options& options)
{
    auto settings = WebEngine::CreateView {};

    for (auto& [scheme, _]: options.schemes)
        settings.schemes.add(scheme);

    for (auto& [scheme, _]: options.streamingSchemes)
        settings.schemes.add(scheme);

    settings.userAgent = options.userAgent;
    settings.ephemeralSession = options.ephemeralSession;
    settings.debugConsole = options.debugConsole;
    settings.transparentBackground = options.transparentBackground;
    settings.defaultContextMenu = options.defaultContextMenu;
    settings.promptForMediaCapture = options.promptForMediaCapture;
    return settings;
}

// What a popup is made with: the opener's own options, whose schemes already
// hold the embedded one, with nothing loaded on construction.
WebView::Options keptOptions(WebView::Options options)
{
    options.embedded.enabled = false;
    options.embedded.autoLoad = false;
    return options;
}

// One streamed scheme response in flight: the resource, and where in its
// served range the next read starts.
struct SchemeStream
{
    StreamingResource resource;
    RangeSize offset = 0;
    RangeSize remaining = 0;
    bool reading = false;
};
} // namespace

struct WebView::PopupInit
{
    Options options;
    detail::MessageOriginPolicy originPolicy;
};

struct WebView::Native
{
    Native(WebView& ownerToUse, const Options& optionsToUse)
        : owner(ownerToUse)
        , originPolicy(optionsToUse)
        , options(keptOptions(optionsToUse))
    {
        backend = detail::makeLinuxWebViewBackend(owner,
                                                  createViewFrom(options),
                                                  [this](WebEngine::Event event)
                                                  { handle(std::move(event)); });
    }

    bool hasEngine() const { return backend.engine != nullptr && !viewFailed; }

    void send(WebEngine::Command command)
    {
        if (backend.engine != nullptr)
            backend.engine->send(std::move(command));
    }

    void setContentFocus(bool focused)
    {
        contentFocused = focused;

        if (backend.surface != nullptr)
            backend.surface->setFocused(focused);

        send(WebEngine::FocusContent {focused});
    }

    // --- Events -------------------------------------------------------------
    //
    // Each handler ends on the app callback it makes, if any: the app may
    // destroy this WebView from inside it.

    void handle(WebEngine::Event event)
    {
        std::visit([this](auto& alternative) { on(alternative); }, event);
    }

    void on(WebEngine::ViewCreated& created)
    {
        if (backend.surface != nullptr)
            backend.surface->viewCreated(created.nativeWindow);
    }

    void on(WebEngine::ViewFailed& failure)
    {
        viewFailed = true;
        LOG("WebView: ", failure.error);
    }

    void on(WebEngine::NavigationStarted& started)
    {
        owner.onNavigationStarted(started.url);
    }

    void on(WebEngine::NavigationFinished& finished)
    {
        owner.onNavigationFinished(finished.url);
    }

    void on(WebEngine::NavigationFailed& failure)
    {
        owner.onNavigationFailed(failure.error);
    }

    void on(WebEngine::NavigationStateChanged& changed) { state = changed; }

    void on(WebEngine::TitleChanged& changed)
    {
        owner.onTitleChanged(changed.title);
    }

    // WebKit hands the handler no frame, so the sender is the view's own
    // document: its URI is the origin, and about:blank is what loadHTML
    // without a base URL leaves there.
    void on(WebEngine::ScriptMessage& message)
    {
        auto& sender = message.senderURL;

        if (!originPolicy.admit(detail::originOf(sender), sender == "about:blank"))
            return;

        auto found = messageHandlers.find(message.name);

        if (found == messageHandlers.end())
            return;

        auto handler = found->second;
        handler(message.body);
    }

    void on(WebEngine::ScriptResult& result)
    {
        auto found = pendingScripts.find(result.id);

        if (found == pendingScripts.end())
            return;

        auto callback = std::move(found->second);
        pendingScripts.erase(found);
        callback(result.result, result.error);
    }

    void on(WebEngine::SnapshotResult& result)
    {
        auto found = pendingSnapshots.find(result.id);

        if (found == pendingSnapshots.end())
            return;

        auto callback = std::move(found->second);
        pendingSnapshots.erase(found);
        callback(std::move(result.body), result.error);
    }

    void on(WebEngine::SchemeRequest& request)
    {
        auto scheme = schemeOfURL(request.url);

        if (auto* provider = findProvider(options.streamingSchemes, scheme))
        {
            beginStream(request, *provider);
            return;
        }

        if (auto* provider = findProvider(options.schemes, scheme))
        {
            serveWhole(request, *provider);
            return;
        }

        send(WebEngine::SchemeResponseFail {request.id,
                                            "No provider serves " + scheme});
    }

    void on(WebEngine::SchemeDataWanted& wanted)
    {
        auto found = streams.find(wanted.id);

        if (found != streams.end())
            readChunk(wanted.id, found->second);
    }

    void on(WebEngine::SchemeRequestCancelled& cancelled)
    {
        streams.erase(cancelled.id);
    }

    void on(WebEngine::ExternalURLRequested& request)
    {
        Apps::openExternalURL(request.url);
    }

    void on(WebEngine::PopupRequested& request) { openPopup(request.url); }

    void on(WebEngine::CloseRequested&) { owner.onClose(); }

    void on(WebEngine::DownloadFinished& finished)
    {
        owner.onDownloadFinished(finished.path);
    }

    void on(WebEngine::DownloadFailed& failure)
    {
        owner.onDownloadFailed(failure.error);
    }

    void on(WebEngine::WebProcessTerminated& terminated)
    {
        owner.onNavigationFailed(terminated.reason);
        owner.onContentProcessTerminated();
    }

    // A click into the helper's page focuses it without going through
    // focusContent(), so the front learns of it here.
    void on(WebEngine::ContentFocusChanged& changed)
    {
        if (!changed.focused)
        {
            contentFocused = false;
            return;
        }

        for (auto* view: detail::registeredWebViews())
            if (view != &owner && view->impl != nullptr)
                view->impl->contentFocused = false;

        contentFocused = true;
        owner.focus();
    }

    // What the page left unhandled goes to onUnhandledKeyEvent and, unless
    // that keeps it, up the WebView's parents as any key would.
    void on(WebEngine::UnhandledKey& key)
    {
        if (!options.forwardUnhandledKeys)
            return;

        auto event = keyEventFrom(key);

        if (owner.onUnhandledKeyEvent && owner.onUnhandledKeyEvent(event))
            return;

        owner.dispatchKeyEvent(event);
    }

    static KeyEvent keyEventFrom(const WebEngine::UnhandledKey& key)
    {
        auto event = KeyEvent {};
        event.type = key.pressed ? KeyEventType::Down : KeyEventType::Up;
        event.keyCode =
            linuxKeyCodeFromEvdev((std::uint32_t) std::max(key.keycode - 8, 0));
        event.modifiers = modifiersFrom(key.state);
        event.characters = key.text;
        event.charactersIgnoringModifiers = key.text;
        return event;
    }

    // GdkModifierType's bits; Super stands in for Command, as it does for
    // eacp's own X11 and Wayland input.
    static ModifierKeys modifiersFrom(std::int64_t state)
    {
        constexpr auto shiftMask = std::int64_t {1} << 0;
        constexpr auto controlMask = std::int64_t {1} << 2;
        constexpr auto altMask = std::int64_t {1} << 3;
        constexpr auto mod4Mask = std::int64_t {1} << 6;
        constexpr auto superMask = std::int64_t {1} << 26;

        return {(state & shiftMask) != 0,
                (state & controlMask) != 0,
                (state & altMask) != 0,
                (state & (mod4Mask | superMask)) != 0};
    }

    // --- Schemes ------------------------------------------------------------

    void serveWhole(const WebEngine::SchemeRequest& request,
                    const ResourceProvider& provider)
    {
        auto response = provider ? provider(request.url) : std::nullopt;

        if (!response)
        {
            send(WebEngine::SchemeResponseFail {request.id, "Resource not found"});
            return;
        }

        send(WebEngine::SchemeResponseHead {request.id,
                                            response->statusCode,
                                            response->mimeType,
                                            {},
                                            (std::int64_t) response->data.size()});
        sendBody(request.id, std::move(response->data));
        send(WebEngine::SchemeResponseEnd {request.id});
    }

    void sendBody(WebEngine::RequestId id, Bytes data)
    {
        if (data.size() <= maxSchemeFrame)
        {
            send(WebEngine::SchemeResponseData {id, std::move(data)});
            return;
        }

        for (auto start = 0; start < data.size(); start += maxSchemeFrame)
        {
            auto end = std::min(start + maxSchemeFrame, data.size());
            auto chunk = Bytes {};
            chunk.assign(data.begin() + start, data.begin() + end);
            send(WebEngine::SchemeResponseData {id, std::move(chunk)});
        }
    }

    void beginStream(const WebEngine::SchemeRequest& request,
                     const StreamingProvider& provider)
    {
        auto resource = provider ? provider(request.url) : std::nullopt;

        if (!resource)
        {
            send(WebEngine::SchemeResponseFail {request.id, "Resource not found"});
            return;
        }

        auto plan = planStreamingResponse(requestHeader(request.headers, "Range"),
                                          *resource);

        send(WebEngine::SchemeResponseHead {
            request.id,
            plan.statusCode,
            resource->mimeType,
            responseHeaders(plan),
            plan.hasBody ? (std::int64_t) plan.served.length : 0});

        if (!plan.hasBody)
        {
            send(WebEngine::SchemeResponseEnd {request.id});
            return;
        }

        auto stream = std::make_shared<SchemeStream>();
        stream->resource = std::move(*resource);
        stream->offset = plan.served.start;
        stream->remaining = plan.served.length;

        streams[request.id] = stream;
        readChunk(request.id, stream);
    }

    // The reader may be slow (a file, a decoder) and may run off the main
    // thread, so it runs on the pool; the engine asks for each next chunk
    // once it has handed the page the last one.
    void readChunk(WebEngine::RequestId id, std::shared_ptr<SchemeStream> stream)
    {
        if (stream->reading)
            return;

        stream->reading = true;
        auto chunk = std::make_shared<Bytes>();

        Threads::ThreadPool::shared().submit(Threads::PoolTask {
            .work =
                [stream, chunk]
            {
                auto want = std::min<RangeSize>(schemeChunkSize, stream->remaining);
                chunk->resize((int) want);

                auto got =
                    want > 0 && stream->resource.read
                        ? stream->resource.read(stream->offset,
                                                ByteSpan {chunk->data(), (int) want})
                        : 0;

                chunk->resize(std::clamp(got, 0, (int) want));
            },
            .onMainThread =
                [weak = self, id, stream, chunk]
            {
                if (auto native = weak.lock())
                    native->chunkRead(id, stream, std::move(*chunk));
            }});
    }

    void chunkRead(WebEngine::RequestId id,
                   const std::shared_ptr<SchemeStream>& stream,
                   Bytes chunk)
    {
        auto found = streams.find(id);

        if (found == streams.end() || found->second != stream)
            return;

        stream->reading = false;

        if (chunk.empty())
        {
            streams.erase(found);
            send(WebEngine::SchemeResponseEnd {id});
            return;
        }

        stream->offset += (RangeSize) chunk.size();
        stream->remaining -= (RangeSize) chunk.size();

        auto finished = stream->remaining == 0;

        if (finished)
            streams.erase(found);

        send(WebEngine::SchemeResponseData {id, std::move(chunk)});

        if (finished)
            send(WebEngine::SchemeResponseEnd {id});
    }

    // --- Popups -------------------------------------------------------------

    // The engine declined the new window; an embedder that takes the popup
    // gets a WebView of its own that loads the URL. It is not the opener's
    // window.open() result: the engine cannot hold the page's call open while
    // the front decides.
    void openPopup(const std::string& url)
    {
        auto popup = OwningPointer<WebView> {
            new WebView {PopupInit {options, originPolicy.forPopup()}}};
        auto* opened = popup.get();

        if (owner.onNewWindowRequested(std::move(popup), url))
        {
            opened->loadURL(url);
            return;
        }

        if (loadDeclinedPopupsInline())
            send(WebEngine::LoadURL {url});
    }

    bool loadDeclinedPopupsInline() const
    {
        return options.loadDeclinedPopupsInline;
    }

    WebView& owner;
    std::weak_ptr<Native> self;
    detail::MessageOriginPolicy originPolicy;
    Options options;
    detail::LinuxWebViewBackend backend;
    WebEngine::NavigationStateChanged state;
    double zoom = 1.0;
    WebEngine::RequestId nextRequestId = 1;
    std::unordered_map<std::string, MessageFunc> messageHandlers;
    std::unordered_map<WebEngine::RequestId, JSCallback> pendingScripts;
    std::unordered_map<WebEngine::RequestId, SnapshotCallback> pendingSnapshots;
    std::unordered_map<WebEngine::RequestId, std::shared_ptr<SchemeStream>> streams;
    bool viewFailed = false;
    bool contentFocused = false;
};

WebView::WebView(PopupInit init)
{
    initNative(std::move(init.options));
    impl->originPolicy = std::move(init.originPolicy);
}

void WebView::initNative(Options options)
{
    impl = std::make_shared<Native>(*this, options);
    impl->self = impl;
    detail::registerWebView(this);

    installWindowDragSupport();
    installWindowControlSupport();

    if (options.driveOffscreenAnimation)
        installOffscreenAnimationSupport();
}

WebView::~WebView()
{
    detail::unregisterWebView(this);
}

void WebView::loadURL(const std::string& url)
{
    if (impl->hasEngine())
        impl->state.isLoading = true;

    impl->send(WebEngine::LoadURL {url});
}

void WebView::loadHTML(const std::string& html, const std::string& baseURL)
{
    if (baseURL.empty())
        impl->originPolicy.trustInlineDocument();

    if (impl->hasEngine())
        impl->state.isLoading = true;

    impl->send(WebEngine::LoadHTML {html, baseURL});
}

void WebView::goBack()
{
    impl->send(WebEngine::GoBack {});
}

void WebView::goForward()
{
    impl->send(WebEngine::GoForward {});
}

void WebView::reload()
{
    impl->send(WebEngine::Reload {});
}

void WebView::stopLoading()
{
    impl->send(WebEngine::StopLoading {});
}

bool WebView::canGoBack() const
{
    return impl->state.canGoBack;
}

bool WebView::canGoForward() const
{
    return impl->state.canGoForward;
}

bool WebView::isLoading() const
{
    return impl->state.isLoading;
}

std::string WebView::getURL() const
{
    return impl->state.url;
}

std::string WebView::getTitle() const
{
    return impl->state.title;
}

void WebView::evaluateJavaScript(const std::string& script,
                                 const JSCallback& callback)
{
    Threads::assertMainThread();

    if (!impl->hasEngine())
    {
        if (callback)
            Threads::callAsync([callback]
                               { callback({}, "WebView not initialized"); });
        return;
    }

    auto id = WebEngine::RequestId {0};

    if (callback)
    {
        id = impl->nextRequestId++;
        impl->pendingScripts[id] = callback;
    }

    impl->send(WebEngine::EvaluateScript {id, script});
}

void WebView::takeSnapshot(SnapshotCallback callback)
{
    if (!callback)
        return;

    auto deliver = detail::withSnapshotDeadline(std::move(callback));
    auto& surface = impl->backend.surface;

    if (surface != nullptr && surface->takesSnapshots())
    {
        surface->takeSnapshot(std::move(deliver));
        return;
    }

    auto id = impl->nextRequestId++;
    impl->pendingSnapshots[id] = std::move(deliver);
    impl->send(WebEngine::TakeSnapshot {id});
}

void WebView::setZoom(double level)
{
    impl->zoom = detail::clampZoom(level);
    impl->send(WebEngine::SetZoom {impl->zoom});
}

double WebView::getZoom() const
{
    return impl->zoom;
}

void WebView::focusContent()
{
    focus();

    for (auto* view: detail::registeredWebViews())
        if (view != this && view->impl->contentFocused)
            view->impl->setContentFocus(false);

    impl->setContentFocus(true);
}

WebView* WebView::focused()
{
    for (auto* view: detail::registeredWebViews())
        if (view->impl != nullptr && view->impl->contentFocused)
            return view;

    return nullptr;
}

bool WebView::isRuntimeAvailable()
{
    return detail::isLinuxWebViewRuntimeAvailable();
}

void WebView::addScriptMessageHandler(const std::string& name,
                                      const MessageFunc& handler)
{
    impl->messageHandlers[name] = handler;
    impl->send(WebEngine::AddMessageHandler {name});
}

void WebView::removeScriptMessageHandler(const std::string& name)
{
    impl->messageHandlers.erase(name);
    impl->send(WebEngine::RemoveMessageHandler {name});
}

void WebView::addUserScript(const std::string& source, bool atDocumentStart)
{
    impl->send(WebEngine::AddUserScript {source, atDocumentStart});
}

void WebView::armFileDrag(const Vector<std::string>&) {}

void WebView::armWindowDrag() {}

void WebView::performWindowControl(const std::string&) {}

void WebView::installKeyEventSupport() {}

void WebView::resized()
{
    View::resized();

    if (impl->backend.surface != nullptr)
        impl->backend.surface->resized();
}

void* WebView::nativeFocusTarget()
{
    return View::nativeFocusTarget();
}

void WebView::hostWindowMoved() {}

void WebView::hostWindowVisibilityChanged(bool) {}

void WebView::visibilityChanged(bool visible)
{
    if (impl->backend.surface != nullptr)
        impl->backend.surface->setVisible(visible);
}

void WebView::mouseDown(const MouseEvent&) {}
void WebView::mouseUp(const MouseEvent&) {}
void WebView::mouseDragged(const MouseEvent&) {}
void WebView::mouseMoved(const MouseEvent&) {}
void WebView::mouseExited(const MouseEvent&) {}
void WebView::mouseWheel(const MouseEvent&) {}

bool WebView::fileDragEnter(const Vector<std::string>&, Point)
{
    return false;
}

bool WebView::fileDragMove(const Vector<std::string>&, Point)
{
    return false;
}

void WebView::fileDragExit() {}
void WebView::filesDropped(const Vector<std::string>&, Point) {}
} // namespace eacp::Graphics
