#pragma once

#include <eacp/Core/Utils/Common.h>
#include <Miro/Reflect.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

// The WebKit engine layer's commands and events: what the engine-agnostic
// WebView front (WebView-Linux.cpp) asks of a WebKit engine, and what the
// engine reports back. Plain values, so the same structs are handed straight
// through in process and serialised as frames across the pipe to a helper
// process. Nothing here touches GLib, GTK or a display.
namespace eacp::Graphics::WebEngine
{
using RequestId = std::int64_t;
using Body = Vector<std::uint8_t>;

struct HeaderField
{
    std::string name;
    std::string value;

    MIRO_REFLECT(name, value)
};

// Commands, front to engine.

// Always the first command: makes the web view. Answered by ViewCreated or
// ViewFailed.
struct CreateView
{
    Vector<std::string> schemes;
    std::string userAgent;
    bool ephemeralSession = false;
    bool debugConsole = true;
    bool transparentBackground = false;
    bool defaultContextMenu = true;
    bool promptForMediaCapture = false;

    MIRO_REFLECT(schemes,
                 userAgent,
                 ephemeralSession,
                 debugConsole,
                 transparentBackground,
                 defaultContextMenu,
                 promptForMediaCapture)
};

struct LoadURL
{
    std::string url;

    MIRO_REFLECT(url)
};

struct LoadHTML
{
    std::string html;
    std::string baseURL;

    MIRO_REFLECT(html, baseURL)
};

struct GoBack
{
    MIRO_REFLECT()
};

struct GoForward
{
    MIRO_REFLECT()
};

struct Reload
{
    MIRO_REFLECT()
};

struct StopLoading
{
    MIRO_REFLECT()
};

// An id of 0 wants no ScriptResult.
struct EvaluateScript
{
    RequestId id = 0;
    std::string script;

    MIRO_REFLECT(id, script)
};

struct AddUserScript
{
    std::string source;
    bool atDocumentStart = true;

    MIRO_REFLECT(source, atDocumentStart)
};

struct AddMessageHandler
{
    std::string name;

    MIRO_REFLECT(name)
};

struct RemoveMessageHandler
{
    std::string name;

    MIRO_REFLECT(name)
};

struct SetZoom
{
    double level = 1.0;

    MIRO_REFLECT(level)
};

struct TakeSnapshot
{
    RequestId id = 0;

    MIRO_REFLECT(id)
};

struct FocusContent
{
    bool focused = true;

    MIRO_REFLECT(focused)
};

// The answer to a SchemeRequest: one head, then any number of data frames,
// then an end, or a fail at any point. A contentLength of -1 is unknown.
struct SchemeResponseHead
{
    RequestId id = 0;
    int statusCode = 200;
    std::string mimeType;
    Vector<HeaderField> headers;
    std::int64_t contentLength = -1;

    MIRO_REFLECT(id, statusCode, mimeType, headers, contentLength)
};

struct SchemeResponseData
{
    RequestId id = 0;
    Body body;

    MIRO_REFLECT(id)
};

struct SchemeResponseEnd
{
    RequestId id = 0;

    MIRO_REFLECT(id)
};

struct SchemeResponseFail
{
    RequestId id = 0;
    std::string error;

    MIRO_REFLECT(id, error)
};

struct Shutdown
{
    MIRO_REFLECT()
};

// Surface commands, which only a helper process's view acts on; an engine in
// process ignores them.

// Moves the view into the X11 window `window` (an XEmbed embedder) as a
// GtkPlug made inside it. Until then the view lives in an off-screen window.
struct EmbedInto
{
    std::int64_t window = 0;

    MIRO_REFLECT(window)
};

// The view's size in points, for the off-screen window. An embedded plug is
// sized by its embedder instead.
struct SetViewSize
{
    int width = 0;
    int height = 0;

    MIRO_REFLECT(width, height)
};

// The pixels per point of the window the view is embedded in. WebKitGTK takes
// its scale from the display once, at startup; the helper turns a different
// scale into zoom on top of the page's own.
struct SetScale
{
    double scale = 1.0;

    MIRO_REFLECT(scale)
};

using Command = std::variant<CreateView,
                             LoadURL,
                             LoadHTML,
                             GoBack,
                             GoForward,
                             Reload,
                             StopLoading,
                             EvaluateScript,
                             AddUserScript,
                             AddMessageHandler,
                             RemoveMessageHandler,
                             SetZoom,
                             TakeSnapshot,
                             FocusContent,
                             SchemeResponseHead,
                             SchemeResponseData,
                             SchemeResponseEnd,
                             SchemeResponseFail,
                             Shutdown,
                             EmbedInto,
                             SetViewSize,
                             SetScale>;

// Events, engine to front.

// The view exists. nativeWindow is the X11 window a helper process's view
// lives in, for the front to embed, and 0 in process.
struct ViewCreated
{
    std::int64_t nativeWindow = 0;

    MIRO_REFLECT(nativeWindow)
};

struct ViewFailed
{
    std::string error;

    MIRO_REFLECT(error)
};

struct NavigationStarted
{
    std::string url;

    MIRO_REFLECT(url)
};

struct NavigationFinished
{
    std::string url;

    MIRO_REFLECT(url)
};

struct NavigationFailed
{
    std::string url;
    std::string error;

    MIRO_REFLECT(url, error)
};

// Everything the front answers synchronously (getURL, canGoBack, ...),
// sent whenever any of it changes.
struct NavigationStateChanged
{
    std::string url;
    std::string title;
    bool canGoBack = false;
    bool canGoForward = false;
    bool isLoading = false;

    bool operator==(const NavigationStateChanged&) const = default;

    MIRO_REFLECT(url, title, canGoBack, canGoForward, isLoading)
};

struct TitleChanged
{
    std::string title;

    MIRO_REFLECT(title)
};

// senderURL is the document the message came from, for the front's
// trustedOrigins check.
struct ScriptMessage
{
    std::string name;
    std::string body;
    std::string senderURL;

    MIRO_REFLECT(name, body, senderURL)
};

struct ScriptResult
{
    RequestId id = 0;
    std::string result;
    std::string error;

    MIRO_REFLECT(id, result, error)
};

// body is PNG bytes, empty with an error.
struct SnapshotResult
{
    RequestId id = 0;
    std::string error;
    Body body;

    MIRO_REFLECT(id, error)
};

struct SchemeRequest
{
    RequestId id = 0;
    std::string url;
    std::string method;
    Vector<HeaderField> headers;

    MIRO_REFLECT(id, url, method, headers)
};

// The engine has handed the page everything it was sent for this request
// and wants the next data frame.
struct SchemeDataWanted
{
    RequestId id = 0;

    MIRO_REFLECT(id)
};

// The page stopped reading: send nothing more for this request.
struct SchemeRequestCancelled
{
    RequestId id = 0;

    MIRO_REFLECT(id)
};

// A navigation to a scheme no web engine renders (mailto:, zoom:, ...),
// which the engine refused; it belongs to the system.
struct ExternalURLRequested
{
    std::string url;

    MIRO_REFLECT(url)
};

// window.open or target="_blank". The engine declined it; the front decides
// what happens to the URL.
struct PopupRequested
{
    std::string url;

    MIRO_REFLECT(url)
};

struct CloseRequested
{
    MIRO_REFLECT()
};

struct DownloadFinished
{
    std::string path;

    MIRO_REFLECT(path)
};

struct DownloadFailed
{
    std::string error;

    MIRO_REFLECT(error)
};

struct WebProcessTerminated
{
    std::string reason;

    MIRO_REFLECT(reason)
};

// The helper's view gained or lost the keyboard focus: the user clicked into
// the page or away from it, which reaches the helper's X11 window and not ours.
struct ContentFocusChanged
{
    bool focused = false;

    MIRO_REFLECT(focused)
};

// A key the page left unhandled, as GDK reported it to the helper's plug:
// the keysym, the X keycode (evdev + 8), the GdkModifierType state and the
// text the key types, empty for one that types none.
struct UnhandledKey
{
    std::int64_t keyval = 0;
    int keycode = 0;
    std::int64_t state = 0;
    bool pressed = true;
    std::string text;

    MIRO_REFLECT(keyval, keycode, state, pressed, text)
};

using Event = std::variant<ViewCreated,
                           ViewFailed,
                           NavigationStarted,
                           NavigationFinished,
                           NavigationFailed,
                           NavigationStateChanged,
                           TitleChanged,
                           ScriptMessage,
                           ScriptResult,
                           SnapshotResult,
                           SchemeRequest,
                           SchemeDataWanted,
                           SchemeRequestCancelled,
                           ExternalURLRequested,
                           PopupRequested,
                           CloseRequested,
                           DownloadFinished,
                           DownloadFailed,
                           WebProcessTerminated,
                           ContentFocusChanged,
                           UnhandledKey>;

// The wire form. A frame is the byte count of its JSON and of its body, each
// 32-bit little endian, then the JSON (the message, tagged by its type's
// name) and then the body, which is the raw bytes of a message's `body`
// member and empty for every message without one.
constexpr auto frameHeaderSize = 8;
constexpr auto maxFrameJsonSize = std::uint32_t {64} * 1024 * 1024;
constexpr auto maxFrameBodySize = std::uint32_t {64} * 1024 * 1024;

struct Frame
{
    std::string json;
    Body body;
};

std::string encodeFrame(const Command& command);
std::string encodeFrame(const Event& event);

// Empty for a frame that holds no command (or event) this build knows.
std::optional<Command> decodeCommand(Frame frame);
std::optional<Event> decodeEvent(Frame frame);

// Cuts a byte stream back into frames. A header that claims more than the
// limits above fails the reader for good: the stream is out of step and
// nothing after it can be trusted.
class FrameReader
{
public:
    void append(std::string_view bytes);

    std::optional<Frame> next();

    bool hasFailed() const;

private:
    std::string buffer;
    std::size_t readOffset = 0;
    bool failed = false;
};
} // namespace eacp::Graphics::WebEngine
