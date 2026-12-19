#pragma once

#include <eacp/Core/Utils/Common.h>
#include <Miro/Reflect.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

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

// Always the first command; answered by ViewCreated or ViewFailed.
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

// Answers a SchemeRequest: a head, any number of data, then an end; a fail at
// any point. A contentLength of -1 is unknown.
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

// Helper only: moves the view into the XEmbed embedder `window` as a GtkPlug.
struct EmbedInto
{
    std::int64_t window = 0;

    MIRO_REFLECT(window)
};

// Helper only: the off-screen window's size in points, ignored once embedded.
struct SetViewSize
{
    int width = 0;
    int height = 0;

    MIRO_REFLECT(width, height)
};

// Helper only: the embedder window's pixels per point.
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

// nativeWindow is the helper's X11 window to embed; 0 in process.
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

struct SchemeDataWanted
{
    RequestId id = 0;

    MIRO_REFLECT(id)
};

// Send nothing more for this request.
struct SchemeRequestCancelled
{
    RequestId id = 0;

    MIRO_REFLECT(id)
};

// A refused navigation to a scheme no web engine renders (mailto:, ...).
struct ExternalURLRequested
{
    std::string url;

    MIRO_REFLECT(url)
};

// window.open or target="_blank", declined by the engine.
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

struct ContentFocusChanged
{
    bool focused = false;

    MIRO_REFLECT(focused)
};

// keyval is the keysym, keycode the X keycode (evdev + 8), state the
// GdkModifierType; text is empty for a key that types none.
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

// A frame: the JSON and body sizes (32-bit little endian), the JSON, the body.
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

// A header over the size limits fails the reader for good.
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
