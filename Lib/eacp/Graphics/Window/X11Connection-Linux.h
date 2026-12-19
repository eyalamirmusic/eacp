#pragma once

#include "../Primitives/Primitives.h"
#include "LinuxWindowSurface-Linux.h"

#include <eacp/Core/Utils/CDeleter.h>
#include <eacp/Core/Utils/Time.h>

#include <xcb/xcb.h>
#include <xcb/xcb_cursor.h>

#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>

namespace eacp::Graphics
{
class View;
class X11Clipboard;
class X11Input;

inline void x11FreeReply(void* reply)
{
    std::free(reply);
}

// Every xcb reply, error and polled event is the caller's to free.
template <typename T>
using X11Reply = CPtr<T, x11FreeReply>;

template <typename T>
X11Reply<T> x11Reply(T* reply)
{
    return X11Reply<T> {reply};
}

template <typename T>
const T& x11EventAs(const xcb_generic_event_t& event)
{
    return *reinterpret_cast<const T*>(&event);
}

int16_t x11ClampPosition(long value);
uint16_t x11ClampSize(long value);

// Leaves a SIGPIPE handler or mask the host installed in place.
void x11IgnoreBrokenPipesUnlessHandled();

struct X11WindowSurface : LinuxWindowSurface
{
    X11WindowSurface();

    // Zero while the window is headless or the connection failed.
    constexpr xcb_window_t getWindow() const { return nativeSurface.window; }

    void setWindow(xcb_window_t window);

    // Set when the server destroyed this window and its children.
    bool inferiorsGone = false;

    // Receives a view child's events too.
    virtual void handleEvent(const xcb_generic_event_t& event);

    virtual void scaleChanged(float newScale);
};

struct X11WindowTarget
{
    xcb_window_t window = 0;
    X11WindowSurface* windowSurface = nullptr;

    // Null for the window's own toplevel, set for a view's child window.
    View* view = nullptr;

    bool operator==(const X11WindowTarget&) const = default;
};

inline constexpr uint32_t x11WindowEventMask =
    XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_EXPOSURE
    | XCB_EVENT_MASK_FOCUS_CHANGE | XCB_EVENT_MASK_PROPERTY_CHANGE
    | XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE
    | XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE
    | XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_ENTER_WINDOW
    | XCB_EVENT_MASK_LEAVE_WINDOW;

inline constexpr uint32_t x11PointerEventMask =
    XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE
    | XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_ENTER_WINDOW
    | XCB_EVENT_MASK_LEAVE_WINDOW;

struct X11OutputInfo
{
    Rect frame;

    // Zero when the mode is unknown.
    int refreshMilliHz = 0;
};

struct X11Atoms
{
    xcb_atom_t wmProtocols = XCB_ATOM_NONE;
    xcb_atom_t wmDeleteWindow = XCB_ATOM_NONE;
    xcb_atom_t wmState = XCB_ATOM_NONE;
    xcb_atom_t wmChangeState = XCB_ATOM_NONE;
    xcb_atom_t netWmName = XCB_ATOM_NONE;
    xcb_atom_t netWmPid = XCB_ATOM_NONE;
    xcb_atom_t utf8String = XCB_ATOM_NONE;
    xcb_atom_t netWmState = XCB_ATOM_NONE;
    xcb_atom_t netWmStateAbove = XCB_ATOM_NONE;
    xcb_atom_t netWmStateMaximizedHorz = XCB_ATOM_NONE;
    xcb_atom_t netWmStateMaximizedVert = XCB_ATOM_NONE;
    xcb_atom_t netWmStateFullscreen = XCB_ATOM_NONE;
    xcb_atom_t netWmStateHidden = XCB_ATOM_NONE;
    xcb_atom_t netActiveWindow = XCB_ATOM_NONE;
    xcb_atom_t motifWmHints = XCB_ATOM_NONE;
    xcb_atom_t clipboard = XCB_ATOM_NONE;
    xcb_atom_t targets = XCB_ATOM_NONE;
    xcb_atom_t incr = XCB_ATOM_NONE;
    xcb_atom_t text = XCB_ATOM_NONE;
    xcb_atom_t textPlain = XCB_ATOM_NONE;
    xcb_atom_t textPlainUtf8 = XCB_ATOM_NONE;
    xcb_atom_t textUriList = XCB_ATOM_NONE;

    xcb_atom_t netWmWindowType = XCB_ATOM_NONE;
    xcb_atom_t netWmWindowTypeNormal = XCB_ATOM_NONE;

    xcb_atom_t xembed = XCB_ATOM_NONE;
    xcb_atom_t xembedInfo = XCB_ATOM_NONE;

    xcb_atom_t eacpSelection = XCB_ATOM_NONE;
};

class X11Connection
{
public:
    X11Connection();
    ~X11Connection();

    X11Connection(const X11Connection&) = delete;
    X11Connection& operator=(const X11Connection&) = delete;

    constexpr bool isValid() const { return connection != nullptr; }

    // False once the server has gone; later windows come up surfaceless.
    constexpr bool isConnected() const { return connected; }

    constexpr xcb_connection_t* getConnection() const { return connection; }
    constexpr xcb_screen_t* getScreen() const { return screen; }

    constexpr const X11Atoms& getAtoms() const { return atoms; }

    // The core keyboard, and -1 when the server has no XKB extension.
    constexpr int32_t getKeyboardDeviceId() const { return keyboardDeviceId; }

    // Null when no cursor theme could be opened.
    constexpr xcb_cursor_context_t* getCursorContext() const { return cursors; }

    // XInput 2.1 or better; false under EACP_X11_NO_XI2=1.
    constexpr bool isXinputAvailable() const { return xinputOpcode != 0; }

    // x11WindowEventMask less the pointer bits XI2 carries.
    uint32_t getWindowEventMask() const;

    void selectPointerEvents(xcb_window_t window);

    // Each device spec keeps its own mask on the window.
    void selectXinputEvents(xcb_window_t window, uint16_t device, uint32_t mask);

    // Never null once the connection came up.
    X11Input* getInput() const;

    // Never null once the connection came up.
    X11Clipboard* getClipboard() const;

    // Cached until a RandR screen or output change; empty with no connection.
    const std::optional<X11OutputInfo>& getPrimaryOutput() const;

    // Pixels per point for a toplevel: Xft.dpi over 96, unrounded.
    constexpr float getScale() const { return scale; }

    void registerWindow(const X11WindowTarget& target);
    void unregisterWindow(xcb_window_t window);
    X11WindowTarget findWindow(xcb_window_t window) const;

    void watchForeignWindow(const X11WindowTarget& watcher);
    void unwatchForeignWindow(const X11WindowSurface& surface);

    // Sees every core event before routing. One per owner; an observer may
    // remove itself, or another, from inside its own call.
    using EventObserver = std::function<void(const xcb_generic_event_t&)>;

    void addEventObserver(const void* owner, EventObserver observer);
    void removeEventObserver(const void* owner);

    void flush();

    // Dispatches as the loop source would; false when the deadline passed.
    bool dispatchUntil(const std::function<bool()>& satisfied,
                       Time::Deadline deadline);

    std::function<void(const xcb_generic_event_t&)> onXkbEvent =
        [](const xcb_generic_event_t&) {};

private:
    void internAtoms();
    void setupXkb();
    void setupXinput();
    void setupRandr();
    void setupXfixes();
    void setupRoot();
    void openCursorContext();

    void resourcesChanged();
    void scaleChanged(float newScale);
    void cursorThemeChanged();

    void outputChanged();
    void openLoopSource();
    void closeLoopSource();
    void prepareForPoll();
    void drainQueuedEvents();
    void readAndDispatch();
    void dispatch(const xcb_generic_event_t& event);
    bool dispatchXinput(const xcb_generic_event_t& event);
    void dispatchToWatchers(const xcb_generic_event_t& event, xcb_window_t window);
    void dispatchToObservers(const xcb_generic_event_t& event);
    void reportError(const xcb_generic_error_t& error);

    void checkForConnectionLoss();
    void connectionLost();

    xcb_connection_t* connection = nullptr;
    xcb_screen_t* screen = nullptr;
    xcb_cursor_context_t* cursors = nullptr;

    std::unique_ptr<X11Input> input;
    std::unique_ptr<X11Clipboard> clipboard;

    X11Atoms atoms;

    mutable std::optional<X11OutputInfo> primaryOutput;

    Vector<X11WindowTarget> windows;
    Vector<X11WindowTarget> watchers;

    struct ObserverEntry
    {
        const void* owner = nullptr;
        EventObserver observer;
    };

    Vector<ObserverEntry> observers;

    float scale = 1.f;

    int screenNumber = 0;
    int loopFd = -1;
    int32_t keyboardDeviceId = -1;
    uint8_t xkbEventBase = 0;
    uint8_t randrEventBase = 0;
    uint8_t xinputOpcode = 0;
    bool randrAvailable = false;
    bool connected = false;
};

// Null when no display could be reached; ignores the preferred window system.
X11Connection* x11Connection();
} // namespace eacp::Graphics
