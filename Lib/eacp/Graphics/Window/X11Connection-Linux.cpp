#include "X11Connection-Linux.h"

#include "../View/X11ViewSurface-Linux.h"
#include "X11Clipboard-Linux.h"
#include "X11Input-Linux.h"

#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/Threads/EventLoop-Linux.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Strings.h>

#include <xcb/randr.h>
#include <xcb/xfixes.h>
#include <xcb/xinput.h>
#include <xkbcommon/xkbcommon-x11.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <iterator>
#include <limits>
#include <poll.h>
#include <signal.h>
#include <string>
#include <string_view>

namespace eacp::Graphics
{
namespace
{
constexpr uint16_t x11RandrVersionMajor = 1;
constexpr uint16_t x11RandrVersionMinor = 5;

constexpr uint16_t x11XinputVersionMajor = 2;
constexpr uint16_t x11XinputVersionMinor = 2;
constexpr uint16_t x11XinputLeastMinor = 1;

constexpr uint32_t x11XinputPointerMask =
    XCB_INPUT_XI_EVENT_MASK_BUTTON_PRESS | XCB_INPUT_XI_EVENT_MASK_BUTTON_RELEASE
    | XCB_INPUT_XI_EVENT_MASK_MOTION | XCB_INPUT_XI_EVENT_MASK_ENTER
    | XCB_INPUT_XI_EVENT_MASK_LEAVE;

// Zero for an event that names no window, and so goes nowhere.
xcb_window_t x11EventWindow(const xcb_generic_event_t& event)
{
    switch (event.response_type & ~0x80)
    {
        case XCB_EXPOSE:
            return x11EventAs<xcb_expose_event_t>(event).window;

        case XCB_CONFIGURE_NOTIFY:
            return x11EventAs<xcb_configure_notify_event_t>(event).window;

        case XCB_MAP_NOTIFY:
            return x11EventAs<xcb_map_notify_event_t>(event).window;

        case XCB_UNMAP_NOTIFY:
            return x11EventAs<xcb_unmap_notify_event_t>(event).window;

        case XCB_REPARENT_NOTIFY:
            return x11EventAs<xcb_reparent_notify_event_t>(event).window;

        case XCB_DESTROY_NOTIFY:
            return x11EventAs<xcb_destroy_notify_event_t>(event).window;

        case XCB_CLIENT_MESSAGE:
            return x11EventAs<xcb_client_message_event_t>(event).window;

        case XCB_PROPERTY_NOTIFY:
            return x11EventAs<xcb_property_notify_event_t>(event).window;

        case XCB_BUTTON_PRESS:
        case XCB_BUTTON_RELEASE:
            return x11EventAs<xcb_button_press_event_t>(event).event;

        case XCB_MOTION_NOTIFY:
            return x11EventAs<xcb_motion_notify_event_t>(event).event;

        case XCB_KEY_PRESS:
        case XCB_KEY_RELEASE:
            return x11EventAs<xcb_key_press_event_t>(event).event;

        case XCB_ENTER_NOTIFY:
        case XCB_LEAVE_NOTIFY:
            return x11EventAs<xcb_enter_notify_event_t>(event).event;

        case XCB_FOCUS_IN:
        case XCB_FOCUS_OUT:
            return x11EventAs<xcb_focus_in_event_t>(event).event;

        case XCB_SELECTION_NOTIFY:
            return x11EventAs<xcb_selection_notify_event_t>(event).requestor;

        case XCB_SELECTION_REQUEST:
            return x11EventAs<xcb_selection_request_event_t>(event).owner;

        case XCB_SELECTION_CLEAR:
            return x11EventAs<xcb_selection_clear_event_t>(event).owner;

        default:
            return XCB_NONE;
    }
}

xcb_screen_t* x11ScreenOf(xcb_connection_t* connection, int number)
{
    auto iterator = xcb_setup_roots_iterator(xcb_get_setup(connection));

    for (auto remaining = number; remaining > 0 && iterator.rem > 0; --remaining)
        xcb_screen_next(&iterator);

    return iterator.data;
}

X11Reply<xcb_randr_get_crtc_info_reply_t>
    x11PrimaryCrtcInfo(xcb_connection_t* connection, xcb_window_t root)
{
    auto primary = x11Reply(xcb_randr_get_output_primary_reply(
        connection, xcb_randr_get_output_primary(connection, root), nullptr));

    if (primary == nullptr || primary->output == XCB_NONE)
        return nullptr;

    auto info = x11Reply(xcb_randr_get_output_info_reply(
        connection,
        xcb_randr_get_output_info(connection, primary->output, XCB_CURRENT_TIME),
        nullptr));

    if (info == nullptr || info->crtc == XCB_NONE)
        return nullptr;

    return x11Reply(xcb_randr_get_crtc_info_reply(
        connection,
        xcb_randr_get_crtc_info(connection, info->crtc, XCB_CURRENT_TIME),
        nullptr));
}

int x11RefreshMilliHz(xcb_connection_t* connection,
                      xcb_window_t root,
                      xcb_randr_mode_t mode)
{
    if (mode == XCB_NONE)
        return 0;

    auto resources = x11Reply(xcb_randr_get_screen_resources_current_reply(
        connection,
        xcb_randr_get_screen_resources_current(connection, root),
        nullptr));

    if (resources == nullptr)
        return 0;

    auto refresh = 0;
    const auto* modes =
        xcb_randr_get_screen_resources_current_modes(resources.get());
    const auto count =
        xcb_randr_get_screen_resources_current_modes_length(resources.get());

    for (auto i = 0; i < count; ++i)
    {
        if (modes[i].id != mode)
            continue;

        const auto ticks = (uint64_t) modes[i].htotal * (uint64_t) modes[i].vtotal;

        if (ticks != 0)
            refresh = (int) ((uint64_t) modes[i].dot_clock * 1000 / ticks);

        break;
    }

    return refresh;
}

Rect x11RootFrame(xcb_connection_t* connection, const xcb_screen_t& screen)
{
    auto frame = Rect {
        0.f, 0.f, (float) screen.width_in_pixels, (float) screen.height_in_pixels};

    auto reply = x11Reply(xcb_get_geometry_reply(
        connection, xcb_get_geometry(connection, screen.root), nullptr));

    if (reply != nullptr && reply->width > 0 && reply->height > 0)
        frame = {0.f, 0.f, (float) reply->width, (float) reply->height};

    return frame;
}

std::string x11ResourceDatabase(xcb_connection_t* connection, xcb_window_t root)
{
    constexpr uint32_t initialWords = 4096;

    auto read = [connection, root](uint32_t words)
    {
        return x11Reply(
            xcb_get_property_reply(connection,
                                   xcb_get_property(connection,
                                                    0,
                                                    root,
                                                    XCB_ATOM_RESOURCE_MANAGER,
                                                    XCB_ATOM_STRING,
                                                    0,
                                                    words),
                                   nullptr));
    };

    auto reply = read(initialWords);

    if (reply == nullptr)
        return {};

    if (reply->bytes_after > 0)
    {
        reply = read(initialWords + (reply->bytes_after + 3) / 4);

        if (reply == nullptr)
            return {};
    }

    return std::string {(const char*) xcb_get_property_value(reply.get()),
                        (size_t) xcb_get_property_value_length(reply.get())};
}

// Matches whole lines only; empty when the key is absent.
std::string x11ResourceValue(std::string_view database, std::string_view key)
{
    for (auto rest = database; !rest.empty();)
    {
        const auto line = Strings::nextLine(rest);
        const auto colon = line.find(':');

        if (colon == std::string_view::npos || line.substr(0, colon) != key)
            continue;

        return std::string {Strings::trimmedView(line.substr(colon + 1), " \t")};
    }

    return {};
}

float x11ScaleFromResources(std::string_view database)
{
    constexpr auto pointsPerInch = 96.f;
    constexpr auto lowestDpi = 24.f;
    constexpr auto highestDpi = 960.f;

    const auto value =
        Strings::tryParse<float>(x11ResourceValue(database, "Xft.dpi"));

    if (!value || *value < lowestDpi || *value > highestDpi)
        return 1.f;

    return *value / pointsPerInch;
}

bool x11ServerIsReachable()
{
    return !getEnvValue("DISPLAY").empty() && !Apps::getAppEnvironment().headless;
}
} // namespace

int16_t x11ClampPosition(long value)
{
    constexpr auto lowest = (long) std::numeric_limits<int16_t>::min();
    constexpr auto highest = (long) std::numeric_limits<int16_t>::max();

    return (int16_t) std::clamp(value, lowest, highest);
}

uint16_t x11ClampSize(long value)
{
    constexpr auto highest = (long) std::numeric_limits<uint16_t>::max();

    return (uint16_t) std::clamp(value, 1L, highest);
}

void x11IgnoreBrokenPipesUnlessHandled()
{
    struct sigaction current {};

    if (::sigaction(SIGPIPE, nullptr, &current) != 0)
        return;

    const auto hasHandler =
        (current.sa_flags & SA_SIGINFO) != 0 || current.sa_handler != SIG_DFL;

    if (hasHandler)
        return;

    struct sigaction ignore {};
    ignore.sa_handler = SIG_IGN;
    ::sigemptyset(&ignore.sa_mask);

    ::sigaction(SIGPIPE, &ignore, nullptr);
}

X11WindowSurface::X11WindowSurface()
{
    viewSurfaces = makeX11ViewSurfaceBackend(*this);
}

void X11WindowSurface::setWindow(xcb_window_t window)
{
    auto* connection = x11Connection();

    if (window == XCB_NONE || connection == nullptr)
    {
        nativeSurface = {};
        return;
    }

    nativeSurface = {NativeSurfaceHandle::Kind::X11,
                     connection->getConnection(),
                     nullptr,
                     window};
}

void X11WindowSurface::handleEvent(const xcb_generic_event_t&) {}

void X11WindowSurface::scaleChanged(float) {}

X11Connection::X11Connection()
{
    x11IgnoreBrokenPipesUnlessHandled();

    auto* opened = xcb_connect(nullptr, &screenNumber);

    if (xcb_connection_has_error(opened) != 0)
    {
        xcb_disconnect(opened);

        LOG("X11: could not connect to the display named by DISPLAY. Windows "
            "will be created without a surface, as they are under "
            "EACP_HEADLESS.");
        return;
    }

    screen = x11ScreenOf(opened, screenNumber);

    if (screen == nullptr)
    {
        xcb_disconnect(opened);

        LOG("X11: the display named by DISPLAY has no screen. Windows will be "
            "created without a surface, as they are under EACP_HEADLESS.");
        return;
    }

    connection = opened;
    connected = true;

    internAtoms();
    setupXkb();
    setupXinput();
    setupRandr();
    setupXfixes();
    setupRoot();
    openCursorContext();

    input = std::make_unique<X11Input>(*this);
    clipboard = std::make_unique<X11Clipboard>(*this);

    openLoopSource();
}

X11Connection::~X11Connection()
{
    clipboard.reset();
    input.reset();

    closeLoopSource();

    if (cursors != nullptr)
        xcb_cursor_context_free(cursors);

    if (connection != nullptr)
        xcb_disconnect(connection);
}

void X11Connection::internAtoms()
{
    struct Request
    {
        const char* name;
        xcb_atom_t X11Atoms::* member;
    };

    static constexpr Request requests[] = {
        {"WM_PROTOCOLS", &X11Atoms::wmProtocols},
        {"WM_DELETE_WINDOW", &X11Atoms::wmDeleteWindow},
        {"WM_STATE", &X11Atoms::wmState},
        {"WM_CHANGE_STATE", &X11Atoms::wmChangeState},
        {"_NET_WM_NAME", &X11Atoms::netWmName},
        {"_NET_WM_PID", &X11Atoms::netWmPid},
        {"UTF8_STRING", &X11Atoms::utf8String},
        {"_NET_WM_STATE", &X11Atoms::netWmState},
        {"_NET_WM_STATE_ABOVE", &X11Atoms::netWmStateAbove},
        {"_NET_WM_STATE_MAXIMIZED_HORZ", &X11Atoms::netWmStateMaximizedHorz},
        {"_NET_WM_STATE_MAXIMIZED_VERT", &X11Atoms::netWmStateMaximizedVert},
        {"_NET_WM_STATE_FULLSCREEN", &X11Atoms::netWmStateFullscreen},
        {"_NET_WM_STATE_HIDDEN", &X11Atoms::netWmStateHidden},
        {"_NET_ACTIVE_WINDOW", &X11Atoms::netActiveWindow},
        {"_MOTIF_WM_HINTS", &X11Atoms::motifWmHints},
        {"CLIPBOARD", &X11Atoms::clipboard},
        {"TARGETS", &X11Atoms::targets},
        {"INCR", &X11Atoms::incr},
        {"TEXT", &X11Atoms::text},
        {"text/plain", &X11Atoms::textPlain},
        {"text/plain;charset=utf-8", &X11Atoms::textPlainUtf8},
        {"text/uri-list", &X11Atoms::textUriList},
        {"EACP_SELECTION", &X11Atoms::eacpSelection},
        {"_NET_WM_WINDOW_TYPE", &X11Atoms::netWmWindowType},
        {"_NET_WM_WINDOW_TYPE_NORMAL", &X11Atoms::netWmWindowTypeNormal},
        {"_XEMBED", &X11Atoms::xembed},
        {"_XEMBED_INFO", &X11Atoms::xembedInfo},
    };

    constexpr auto count = std::size(requests);

    xcb_intern_atom_cookie_t cookies[count] = {};

    for (auto i = size_t {0}; i < count; ++i)
        cookies[i] = xcb_intern_atom(connection,
                                     0,
                                     (uint16_t) std::strlen(requests[i].name),
                                     requests[i].name);

    for (auto i = size_t {0}; i < count; ++i)
    {
        if (auto reply =
                x11Reply(xcb_intern_atom_reply(connection, cookies[i], nullptr)))
            atoms.*(requests[i].member) = reply->atom;
    }
}

void X11Connection::setupXkb()
{
    auto eventBase = uint8_t {0};

    if (xkb_x11_setup_xkb_extension(connection,
                                    XKB_X11_MIN_MAJOR_XKB_VERSION,
                                    XKB_X11_MIN_MINOR_XKB_VERSION,
                                    XKB_X11_SETUP_XKB_EXTENSION_NO_FLAGS,
                                    nullptr,
                                    nullptr,
                                    &eventBase,
                                    nullptr)
        == 0)
    {
        LOG("X11: the server has no XKB extension, so keyboard input will not "
            "be translated.");
        return;
    }

    xkbEventBase = eventBase;
    keyboardDeviceId = xkb_x11_get_core_keyboard_device_id(connection);
}

void X11Connection::setupXinput()
{
    if (getEnvFlag("EACP_X11_NO_XI2"))
    {
        LOG("X11: EACP_X11_NO_XI2 is set, so the pointer is the core one: "
            "scrolling arrives as buttons 4-7 and a mouse lock measures "
            "itself from the warps that recentre it.");
        return;
    }

    const auto* extension = xcb_get_extension_data(connection, &xcb_input_id);

    if (extension == nullptr || extension->present == 0)
        return;

    auto reply = x11Reply(xcb_input_xi_query_version_reply(
        connection,
        xcb_input_xi_query_version(
            connection, x11XinputVersionMajor, x11XinputVersionMinor),
        nullptr));

    if (reply == nullptr)
        return;

    const auto usable = reply->major_version > x11XinputVersionMajor
                        || (reply->major_version == x11XinputVersionMajor
                            && reply->minor_version >= x11XinputLeastMinor);

    if (usable)
        xinputOpcode = extension->major_opcode;
}

X11Input* X11Connection::getInput() const
{
    return input.get();
}

X11Clipboard* X11Connection::getClipboard() const
{
    return clipboard.get();
}

uint32_t X11Connection::getWindowEventMask() const
{
    return isXinputAvailable() ? x11WindowEventMask & ~x11PointerEventMask
                               : x11WindowEventMask;
}

void X11Connection::selectPointerEvents(xcb_window_t window)
{
    selectXinputEvents(window, XCB_INPUT_DEVICE_ALL_MASTER, x11XinputPointerMask);
}

void X11Connection::selectXinputEvents(xcb_window_t window,
                                       uint16_t device,
                                       uint32_t mask)
{
    if (!isXinputAvailable() || !isConnected() || window == XCB_NONE)
        return;

    struct Selection
    {
        xcb_input_event_mask_t header;
        uint32_t mask;
    };

    auto selection = Selection {};
    selection.header.deviceid = device;
    selection.header.mask_len = 1;
    selection.mask = mask;

    xcb_input_xi_select_events(connection, window, 1, &selection.header);
}

void X11Connection::setupRandr()
{
    const auto* extension = xcb_get_extension_data(connection, &xcb_randr_id);

    if (extension == nullptr || extension->present == 0)
        return;

    auto reply = x11Reply(xcb_randr_query_version_reply(
        connection,
        xcb_randr_query_version(
            connection, x11RandrVersionMajor, x11RandrVersionMinor),
        nullptr));

    if (reply == nullptr)
        return;

    randrAvailable = reply->major_version > 1 || reply->minor_version >= 3;

    if (!randrAvailable)
        return;

    randrEventBase = extension->first_event;

    xcb_randr_select_input(connection,
                           screen->root,
                           XCB_RANDR_NOTIFY_MASK_SCREEN_CHANGE
                               | XCB_RANDR_NOTIFY_MASK_CRTC_CHANGE
                               | XCB_RANDR_NOTIFY_MASK_OUTPUT_CHANGE);
}

void X11Connection::setupXfixes()
{
    const auto* extension = xcb_get_extension_data(connection, &xcb_xfixes_id);

    if (extension == nullptr || extension->present == 0)
        return;

    x11Reply(xcb_xfixes_query_version_reply(
        connection,
        xcb_xfixes_query_version(
            connection, XCB_XFIXES_MAJOR_VERSION, XCB_XFIXES_MINOR_VERSION),
        nullptr));
}

void X11Connection::setupRoot()
{
    const uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;

    xcb_change_window_attributes(connection, screen->root, XCB_CW_EVENT_MASK, &mask);

    scale = x11ScaleFromResources(x11ResourceDatabase(connection, screen->root));
}

void X11Connection::openCursorContext()
{
    if (xcb_cursor_context_new(connection, screen, &cursors) != 0)
    {
        cursors = nullptr;
        LOG("X11: no cursor theme could be opened; the pointer keeps whatever "
            "shape the window manager gave it.");
    }
}

void X11Connection::resourcesChanged()
{
    const auto database = x11ResourceDatabase(connection, screen->root);

    scaleChanged(x11ScaleFromResources(database));
    cursorThemeChanged();
}

void X11Connection::scaleChanged(float newScale)
{
    if (newScale <= 0.f || newScale == scale)
        return;

    scale = newScale;

    auto surfaces = Vector<X11WindowSurface*> {};

    for (const auto& target: windows)
        if (target.windowSurface != nullptr
            && !surfaces.contains(target.windowSurface))
            surfaces.add(target.windowSurface);

    for (auto* surface: surfaces)
        surface->scaleChanged(scale);
}

void X11Connection::cursorThemeChanged()
{
    if (cursors != nullptr)
        xcb_cursor_context_free(cursors);

    cursors = nullptr;

    openCursorContext();

    if (input != nullptr)
        input->cursorThemeChanged();
}

void X11Connection::outputChanged()
{
    primaryOutput.reset();

    getPrimaryOutput();

    x11FramePacerRateChanged();
}

void X11Connection::openLoopSource()
{
    loopFd = xcb_get_file_descriptor(connection);

    Threads::addLoopSource(
        loopFd, POLLIN, [this] { readAndDispatch(); }, [this] { prepareForPoll(); });
}

void X11Connection::closeLoopSource()
{
    if (loopFd >= 0)
    {
        Threads::removeLoopSource(loopFd);
        loopFd = -1;
    }
}

// Call immediately before poll().
void X11Connection::prepareForPoll()
{
    if (!isConnected())
        return;

    drainQueuedEvents();
    flush();
}

void X11Connection::drainQueuedEvents()
{
    while (auto event = x11Reply(xcb_poll_for_queued_event(connection)))
        dispatch(*event);
}

void X11Connection::readAndDispatch()
{
    if (!isConnected())
        return;

    while (auto event = x11Reply(xcb_poll_for_event(connection)))
        dispatch(*event);

    checkForConnectionLoss();
}

void X11Connection::reportError(const xcb_generic_error_t& error)
{
    LOG("X11: protocol error ",
        (int) error.error_code,
        " from request ",
        (int) error.major_code,
        ".",
        (int) error.minor_code,
        " on resource ",
        (unsigned) error.resource_id);
}

void X11Connection::dispatch(const xcb_generic_event_t& event)
{
    if ((event.response_type & 0x7f) == 0)
    {
        reportError(x11EventAs<xcb_generic_error_t>(event));
        return;
    }

    if (xkbEventBase != 0 && (event.response_type & ~0x80) == xkbEventBase)
    {
        onXkbEvent(event);
        return;
    }

    if (dispatchXinput(event))
        return;

    if (clipboard != nullptr && clipboard->handleEvent(event))
        return;

    if (randrEventBase != 0)
    {
        const auto randr = (event.response_type & ~0x80) - randrEventBase;

        if (randr == XCB_RANDR_SCREEN_CHANGE_NOTIFY || randr == XCB_RANDR_NOTIFY)
        {
            outputChanged();
            return;
        }
    }

    if (!observers.empty())
        dispatchToObservers(event);

    const auto window = x11EventWindow(event);

    if (window == XCB_NONE)
        return;

    if (screen != nullptr && window == screen->root
        && (event.response_type & ~0x80) == XCB_PROPERTY_NOTIFY)
    {
        if (x11EventAs<xcb_property_notify_event_t>(event).atom
            == XCB_ATOM_RESOURCE_MANAGER)
            resourcesChanged();

        return;
    }

    if (auto target = findWindow(window); target.windowSurface != nullptr)
        target.windowSurface->handleEvent(event);

    if (!watchers.empty())
        dispatchToWatchers(event, window);
}

bool X11Connection::dispatchXinput(const xcb_generic_event_t& event)
{
    if (xinputOpcode == 0 || (event.response_type & ~0x80) != XCB_GE_GENERIC)
        return false;

    if (x11EventAs<xcb_ge_generic_event_t>(event).extension != xinputOpcode)
        return false;

    if (input != nullptr)
        input->xinputEvent(event);

    return true;
}

void X11Connection::dispatchToWatchers(const xcb_generic_event_t& event,
                                       xcb_window_t window)
{
    for (auto watching = watchers; const auto& watcher: watching)
        if (watcher.window == window && watchers.contains(watcher))
            watcher.windowSurface->handleEvent(event);
}

void X11Connection::dispatchToObservers(const xcb_generic_event_t& event)
{
    auto owners = Vector<const void*> {};

    for (const auto& entry: observers)
        owners.add(entry.owner);

    for (const auto* owner: owners)
    {
        auto observer = EventObserver {};

        for (const auto& entry: observers)
            if (entry.owner == owner)
                observer = entry.observer;

        if (observer)
            observer(event);
    }
}

void X11Connection::addEventObserver(const void* owner, EventObserver observer)
{
    removeEventObserver(owner);
    observers.add({owner, std::move(observer)});
}

void X11Connection::removeEventObserver(const void* owner)
{
    observers.removeIndexesMatching([owner](const ObserverEntry& entry)
                                    { return entry.owner == owner; });
}

void X11Connection::checkForConnectionLoss()
{
    if (connected && xcb_connection_has_error(connection) != 0)
        connectionLost();
}

void X11Connection::connectionLost()
{
    if (!connected)
        return;

    LOG("X11: the connection to the display server was lost. Windows are now "
        "surfaceless, as they are under EACP_HEADLESS.");

    connected = false;

    closeLoopSource();

    if (clipboard != nullptr)
        clipboard->connectionLost();

    auto lost = Vector<X11WindowSurface*> {};

    for (const auto& target: windows)
        if (target.windowSurface != nullptr && !lost.contains(target.windowSurface))
            lost.add(target.windowSurface);

    for (auto* surface: lost)
        surface->onConnectionLost();

    windows.clear();
    watchers.clear();
}

void X11Connection::flush()
{
    if (!isConnected())
        return;

    xcb_flush(connection);
    checkForConnectionLoss();
}

bool X11Connection::dispatchUntil(const std::function<bool()>& satisfied,
                                  Time::Deadline deadline)
{
    while (isConnected())
    {
        drainQueuedEvents();

        if (satisfied())
            return true;

        flush();

        if (!isConnected() || deadline.expired())
            break;

        auto watched = pollfd {xcb_get_file_descriptor(connection), POLLIN, 0};
        const auto left =
            (int) std::clamp<int64_t>(deadline.remaining().count, 0, 1000);

        if (::poll(&watched, 1, left) < 0 && errno != EINTR)
            break;

        readAndDispatch();
    }

    return satisfied();
}

const std::optional<X11OutputInfo>& X11Connection::getPrimaryOutput() const
{
    if (primaryOutput || !isConnected() || screen == nullptr)
        return primaryOutput;

    auto output = X11OutputInfo {x11RootFrame(connection, *screen), 0};

    if (auto crtc =
            randrAvailable ? x11PrimaryCrtcInfo(connection, screen->root) : nullptr)
    {
        if (crtc->width > 0 && crtc->height > 0)
        {
            output.frame = {(float) crtc->x,
                            (float) crtc->y,
                            (float) crtc->width,
                            (float) crtc->height};
            output.refreshMilliHz =
                x11RefreshMilliHz(connection, screen->root, crtc->mode);
        }
    }

    primaryOutput = output;

    return primaryOutput;
}

void X11Connection::registerWindow(const X11WindowTarget& target)
{
    auto window = target.window;

    windows.removeIndexesMatching([window](const X11WindowTarget& existing)
                                  { return existing.window == window; });

    windows.add(target);
}

void X11Connection::unregisterWindow(xcb_window_t window)
{
    windows.removeIndexesMatching([window](const X11WindowTarget& target)
                                  { return target.window == window; });
}

void X11Connection::watchForeignWindow(const X11WindowTarget& watcher)
{
    unwatchForeignWindow(*watcher.windowSurface);

    watchers.add(watcher);
}

void X11Connection::unwatchForeignWindow(const X11WindowSurface& surface)
{
    watchers.removeIndexesMatching([&surface](const X11WindowTarget& watcher)
                                   { return watcher.windowSurface == &surface; });
}

X11WindowTarget X11Connection::findWindow(xcb_window_t window) const
{
    for (const auto& target: windows)
        if (target.window == window)
            return target;

    return {};
}

// Never destroyed.
X11Connection* x11Connection()
{
    static auto* instance = []() -> X11Connection*
    {
        if (!x11ServerIsReachable())
            return nullptr;

        auto* opened = new X11Connection();

        if (!opened->isValid())
        {
            delete opened;
            return nullptr;
        }

        return opened;
    }();

    return instance;
}
} // namespace eacp::Graphics
