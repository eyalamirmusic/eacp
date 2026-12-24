#pragma once

#include "../Common.h"

#include "ScriptHost.h"

#include <eacp/Core/Threads/Async.h>
#include <eacp/Core/Utils/Range.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/Graphics/View/View.h>

namespace eacp::Graphics
{
using Bytes = Vector<std::uint8_t>;
using ByteSpan = Span<std::uint8_t>;
using ByteView = Span<const std::uint8_t>;

using RangeSize = std::uint64_t;
using ByteRange = Range<RangeSize>;

struct ResourceResponse
{
    std::string mimeType;
    Bytes data;
    int statusCode = 200;
};

using ResourceProvider =
    std::function<std::optional<ResourceResponse>(std::string_view url)>;

using FileProvider = std::function<std::optional<ByteView>(std::string_view path)>;

// Fills `out` from byte `offset` and returns the bytes written, 0 at the end.
// May be called off the main thread.
using ResourceReader = std::function<int(RangeSize offset, ByteSpan out)>;

struct StreamingResource
{
    std::string mimeType;
    RangeSize size = 0;
    ResourceReader read;
    int statusCode = 200;
};

using StreamingProvider =
    std::function<std::optional<StreamingResource>(std::string_view url)>;

std::string mimeForPath(std::string_view path);

std::string pathFromURL(std::string_view url,
                        std::string_view indexFile = "index.html");

// The percent-decoded absolute path, with its leading slash; empty if none.
std::string fileURLToPath(std::string_view url);

FileProvider fromResEmbed(std::string category);

// Serves files under `roots` (any readable file when empty) for
// Options::streamingSchemes.
StreamingProvider fileStreamProvider(
    Vector<std::string> roots,
    std::function<std::string(std::string_view path)> mimeForFile = {});

struct WebViewNativeAccess;

class WebView
    : public View
    , public ScriptHost
{
public:
    using DraggableFile = ::eacp::Graphics::DraggableFile;
    using DraggableFileList = ::eacp::Graphics::DraggableFileList;

    // Platform support for each option: README.md, "Options".
    struct Options
    {
        struct Embedded
        {
            bool enabled = false;
            FileProvider provider;
            std::string scheme = "app";
            std::string host = "local";
            std::string indexFile = "index.html";
            std::string devServerURL = "http://localhost:5173";
            bool preferDevServer = true;
            int devServerProbeTimeoutMs = 150;
            bool autoLoad = true;
        };

        std::unordered_map<std::string, ResourceProvider> schemes;
        std::unordered_map<std::string, StreamingProvider> streamingSchemes;
        Embedded embedded;
        bool debugConsole = true;
        bool transparentBackground = false;

        // Empty keeps the platform's own User-Agent.
        std::string userAgent;

        // Windows: WebViews in one executable that declare different schemes
        // need distinct suffixes.
        std::string userDataFolderSuffix;

        bool statusBar = false;
        bool defaultContextMenu = true;

        // When onNewWindowRequested declines, load the URL in this view (true)
        // or drop it (false).
        bool loadDeclinedPopupsInline = true;

        // Origins allowed to post messages, e.g. "https://example.com". Empty
        // trusts only the view's own content; "*" trusts every origin.
        Vector<std::string> trustedOrigins;

        // macOS/iOS: an in-memory data store that dies with the view.
        bool ephemeralSession = false;

        // macOS: the first click on an unfocused window reaches the page.
        bool acceptFirstMouse = false;

        // Keys the page does not consume go to onUnhandledKeyEvent, then on to
        // the host, a few ms after the original event.
        bool forwardUnhandledKeys = false;

        bool promptForMediaCapture = false;

        // Keeps requestAnimationFrame running off-screen, on a ~60 Hz timer,
        // for snapshot and test hosts.
        bool driveOffscreenAnimation = false;
    };

    WebView();
    explicit WebView(Options options);
    ~WebView() override;

    void loadURL(const std::string& url);
    void loadHTML(const std::string& html, const std::string& baseURL = "");

    void goBack();
    void goForward();
    void reload();
    void stopLoading();

    bool canGoBack() const;
    bool canGoForward() const;
    bool isLoading() const;

    std::string getURL() const;
    std::string getTitle() const;

    using JSCallback =
        std::function<void(const std::string& result, const std::string& error)>;

    void evaluateJavaScript(const std::string& script, const JSCallback& callback);
    void evaluateJavaScript(const std::string& script) override;

    // Rejects with the error message if the script threw. Settles on the main
    // thread.
    Threads::Async<std::string> callJS(const std::string& script);

    using SnapshotCallback =
        std::function<void(Bytes pngBytes, const std::string& error)>;

    // The callback runs exactly once, on the main thread, possibly seconds
    // later with empty bytes and an error.
    void takeSnapshot(SnapshotCallback callback);

    // renderToImage leaves the web region blank; renderToImageAsync includes it.
    bool hasAsyncContent() const override;
    void captureAsyncContent(float scale, std::function<void(Image)> done) override;

    void zoomIn();
    void zoomOut();
    void resetZoom();
    void setZoom(double level);
    double getZoom() const;

    // Call before a JS focus() that should leave a page input ready for typing.
    void focusContent();

    static WebView* focused();

    // Call before constructing a WebView: false when the platform runtime
    // (e.g. Windows' WebView2 Runtime) is missing.
    static bool isRuntimeAvailable();

    void addScriptMessageHandler(const std::string& name,
                                 const MessageFunc& handler) override;
    void removeScriptMessageHandler(const std::string& name) override;

    void addUserScript(const std::string& source,
                       bool atDocumentStart = true) override;

    // Applies to the next mouse gesture. macOS and Windows; asserts on iOS.
    void armFileDrag(const Vector<std::string>& paths) override;

    // Applies to the next mouse gesture. macOS and Windows; asserts on iOS.
    void armWindowDrag();

    std::function<void(const std::string& url)> onNavigationStarted = [](auto&&) {};
    std::function<void(const std::string& url)> onNavigationFinished = [](auto&&) {};
    std::function<void(const std::string& error)> onNavigationFailed = [](auto&&) {};
    std::function<void(const std::string& title)> onTitleChanged = [](auto&&) {};

    // The process rendering the page died: WebKit's content process on Apple
    // platforms, WebView2's renderer on Windows, the WebKitGTK web process on
    // Linux. The view reloads the page itself; this only reports it.
    std::function<void()> onContentProcessTerminated = [] {};

    std::function<bool(OwningPointer<WebView> popup, const std::string& url)>
        onNewWindowRequested = [](auto&&, auto&&) { return false; };

    // In the page's client CSS pixels; `inside` is false outside the window.
    struct FileDragPoint
    {
        double x = 0;
        double y = 0;
        bool inside = false;
    };

    std::function<void()> onFileDragStarted = [] {};

    // Windows only.
    std::function<void(FileDragPoint)> onFileDragMoved = [](auto&&) {};
    std::function<void(FileDragPoint)> onFileDragEnded = [](auto&&) {};

    std::function<void()> onClose = [] {};

    // Apple only (macOS 11.3+, iOS 14.5+); files land in Downloads.
    std::function<void(const std::string& path)> onDownloadFinished = [](auto&&) {};
    std::function<void(const std::string& error)> onDownloadFailed = [](auto&&) {};

    // With Options::forwardUnhandledKeys. Return true to consume the key.
    std::function<bool(const KeyEvent&)> onUnhandledKeyEvent;

    struct Native;

protected:
    void resized() override;
    void* nativeFocusTarget() override;

    void hostWindowMoved() override;
    void hostWindowVisibilityChanged(bool visible) override;
    void visibilityChanged(bool visible) override;

    void mouseDown(const MouseEvent&) override;
    void mouseUp(const MouseEvent&) override;
    void mouseDragged(const MouseEvent&) override;
    void mouseMoved(const MouseEvent&) override;
    void mouseExited(const MouseEvent&) override;
    void mouseWheel(const MouseEvent&) override;

    bool fileDragEnter(const Vector<std::string>& files, Point position) override;
    bool fileDragMove(const Vector<std::string>& files, Point position) override;
    void fileDragExit() override;
    void filesDropped(const Vector<std::string>& files, Point position) override;

private:
    friend struct WebViewNativeAccess;

    struct PopupInit;
    explicit WebView(PopupInit init);
    void initNative(Options options);
    void installWindowDragSupport();
    void installWindowControlSupport();
    void installOffscreenAnimationSupport();
    void installKeyEventSupport();
    void performWindowControl(const std::string& action);
    std::shared_ptr<Native> impl;
};

WebView::Options embeddedOptions(std::string category);
} // namespace eacp::Graphics
