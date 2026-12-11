#pragma once

#include "LinuxTestSupport-Linux.h"

#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Graphics/Window/X11Connection-Linux.h>

#include <xcb/xcb.h>

#if EACP_HAS_XTEST
#include <xcb/xtest.h>
#endif

#include <algorithm>
#include <cstring>
#include <optional>
#include <string>

// What the X11 suites (X11Window, X11Clipboard, EmbeddedView,
// NativeChildSurface) share: a connection of the test's own, so what a case
// asserts about a window comes from the server rather than from the backend
// under test, the questions they ask the server on it, and the XTest input
// they drive the server's seat with.

namespace eacp::Graphics
{
// Only the environment: a suite that has to know a window really comes up
// asks that on top of this.
inline bool x11DisplaySelected()
{
    if (Apps::getAppEnvironment().headless)
        return false;

    if (getEnvValue("EACP_WINDOW_SYSTEM") != "x11")
        return false;

    return !getEnvValue("DISPLAY").empty();
}

inline xcb_atom_t internAtom(xcb_connection_t* connection, const char* name)
{
    const auto reply = x11Reply(xcb_intern_atom_reply(
        connection,
        xcb_intern_atom(connection, 0, (uint16_t) std::strlen(name), name),
        nullptr));

    return reply ? reply->atom : (xcb_atom_t) XCB_ATOM_NONE;
}

struct TestConnection
{
    TestConnection()
        : connection(xcb_connect(nullptr, nullptr))
    {
        if (xcb_connection_has_error(connection) != 0)
        {
            xcb_disconnect(connection);
            connection = nullptr;
        }
    }

    ~TestConnection()
    {
        if (connection != nullptr)
            xcb_disconnect(connection);
    }

    TestConnection(const TestConnection&) = delete;
    TestConnection& operator=(const TestConnection&) = delete;

    operator xcb_connection_t*() const { return connection; }

    bool isValid() const { return connection != nullptr; }

    xcb_screen_t* screen() const
    {
        return xcb_setup_roots_iterator(xcb_get_setup(connection)).data;
    }

    xcb_window_t root() const { return screen()->root; }

    xcb_atom_t intern(const char* name) const
    {
        return internAtom(connection, name);
    }

    xcb_connection_t* connection = nullptr;
};

struct TestGeometry
{
    bool found = false;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

inline TestGeometry geometryOf(xcb_connection_t* connection, xcb_window_t window)
{
    if (connection == nullptr || window == XCB_NONE)
        return {};

    const auto reply = x11Reply(xcb_get_geometry_reply(
        connection, xcb_get_geometry(connection, window), nullptr));

    if (!reply)
        return {};

    return {true, reply->x, reply->y, reply->width, reply->height};
}

inline xcb_window_t parentOf(xcb_connection_t* connection, xcb_window_t window)
{
    if (connection == nullptr || window == XCB_NONE)
        return XCB_NONE;

    const auto reply = x11Reply(xcb_query_tree_reply(
        connection, xcb_query_tree(connection, window), nullptr));

    return reply ? reply->parent : (xcb_window_t) XCB_NONE;
}

// XCB_MAP_STATE_UNMAPPED, _UNVIEWABLE or _VIEWABLE, and nothing for a window
// that does not exist.
inline std::optional<uint8_t> mapStateOf(xcb_connection_t* connection,
                                         xcb_window_t window)
{
    if (connection == nullptr || window == XCB_NONE)
        return {};

    const auto reply = x11Reply(xcb_get_window_attributes_reply(
        connection, xcb_get_window_attributes(connection, window), nullptr));

    if (!reply)
        return {};

    return reply->map_state;
}

inline bool isMapped(xcb_connection_t* connection, xcb_window_t window)
{
    return mapStateOf(connection, window).value_or(XCB_MAP_STATE_UNMAPPED)
           != XCB_MAP_STATE_UNMAPPED;
}

inline bool isViewable(xcb_connection_t* connection, xcb_window_t window)
{
    return mapStateOf(connection, window) == XCB_MAP_STATE_VIEWABLE;
}

inline xcb_window_t focusedWindow(xcb_connection_t* connection)
{
    if (connection == nullptr)
        return XCB_NONE;

    const auto reply = x11Reply(xcb_get_input_focus_reply(
        connection, xcb_get_input_focus(connection), nullptr));

    return reply ? reply->focus : (xcb_window_t) XCB_NONE;
}

// Where the window's top left really is, whatever a window manager's frame put
// around it, so a local point can be aimed at in root coordinates.
inline Point rootOriginOf(xcb_connection_t* connection, xcb_window_t window)
{
    const auto root = xcb_setup_roots_iterator(xcb_get_setup(connection)).data->root;

    const auto reply = x11Reply(xcb_translate_coordinates_reply(
        connection,
        xcb_translate_coordinates(connection, window, root, 0, 0),
        nullptr));

    if (!reply)
        return {};

    return {(float) reply->dst_x, (float) reply->dst_y};
}

// The xrdb database: one STRING property on the root that the whole display
// shares, and where Xft.dpi and the cursor theme come from.
inline std::string resourceDatabaseOf(xcb_connection_t* connection)
{
    const auto root = xcb_setup_roots_iterator(xcb_get_setup(connection)).data->root;

    const auto reply =
        x11Reply(xcb_get_property_reply(connection,
                                        xcb_get_property(connection,
                                                         0,
                                                         root,
                                                         XCB_ATOM_RESOURCE_MANAGER,
                                                         XCB_ATOM_STRING,
                                                         0,
                                                         65536),
                                        nullptr));

    if (!reply)
        return {};

    return {(const char*) xcb_get_property_value(reply.get()),
            (size_t) xcb_get_property_value_length(reply.get())};
}

inline void writeResourceDatabase(xcb_connection_t* connection,
                                  const std::string& database)
{
    const auto root = xcb_setup_roots_iterator(xcb_get_setup(connection)).data->root;

    xcb_change_property(connection,
                        XCB_PROP_MODE_REPLACE,
                        root,
                        XCB_ATOM_RESOURCE_MANAGER,
                        XCB_ATOM_STRING,
                        8,
                        (uint32_t) database.size(),
                        database.c_str());
    xcb_flush(connection);
}

// A view that remembers what it was told, and nothing else. Mouse events only
// reach a view that asks for them.
struct RecordingView : View
{
    RecordingView() { getProperties().handlesMouseEvents = true; }

    void mouseDown(const MouseEvent& event) override { downs.add(event); }
    void mouseUp(const MouseEvent& event) override { ups.add(event); }
    void mouseDragged(const MouseEvent& event) override { drags.add(event); }
    void mouseMoved(const MouseEvent& event) override { moves.add(event); }
    void mouseWheel(const MouseEvent& event) override { wheels.add(event); }
    void keyDown(const KeyEvent& event) override { keyDowns.add(event); }
    void keyUp(const KeyEvent& event) override { keyUps.add(event); }

    void forget()
    {
        downs.clear();
        ups.clear();
        drags.clear();
        moves.clear();
        wheels.clear();
        keyDowns.clear();
        keyUps.clear();
    }

    Vector<MouseEvent> downs;
    Vector<MouseEvent> ups;
    Vector<MouseEvent> drags;
    Vector<MouseEvent> moves;
    Vector<MouseEvent> wheels;
    Vector<KeyEvent> keyDowns;
    Vector<KeyEvent> keyUps;
};

template <typename Base = View>
struct X11PresentingView : PresentingViewOf<Base>
{
    xcb_window_t id() const { return (xcb_window_t) this->record.handle.window; }
};

// What a DAW owns: a window on a connection of its own, in the far corner
// where no other suite's window lands.
struct HostWindow
{
    HostWindow(TestConnection& connectionToUse,
               int width,
               int height,
               const char* title = "eacp test host")
        : connection(connectionToUse.connection)
    {
        if (!connectionToUse.isValid())
            return;

        auto* screen = connectionToUse.screen();

        window = xcb_generate_id(connection);

        const auto x = std::max((int) screen->width_in_pixels - width - 40, 0);
        const auto y = std::max((int) screen->height_in_pixels - height - 40, 0);

        const uint32_t values[] = {screen->black_pixel,
                                   XCB_EVENT_MASK_STRUCTURE_NOTIFY};

        xcb_create_window(connection,
                          XCB_COPY_FROM_PARENT,
                          window,
                          screen->root,
                          (int16_t) x,
                          (int16_t) y,
                          (uint16_t) width,
                          (uint16_t) height,
                          0,
                          XCB_WINDOW_CLASS_INPUT_OUTPUT,
                          screen->root_visual,
                          XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK,
                          values);

        xcb_change_property(connection,
                            XCB_PROP_MODE_REPLACE,
                            window,
                            XCB_ATOM_WM_NAME,
                            XCB_ATOM_STRING,
                            8,
                            (uint32_t) std::strlen(title),
                            title);

        xcb_map_window(connection, window);

        raise();
    }

    ~HostWindow() { destroyNow(); }

    HostWindow(const HostWindow&) = delete;
    HostWindow& operator=(const HostWindow&) = delete;

    // Nothing else on this display may be over the host: with no window
    // manager the stack is the client's own to change, and a desktop session's
    // window manager restacks on its own time.
    void raise()
    {
        const uint32_t above = XCB_STACK_MODE_ABOVE;

        xcb_configure_window(
            connection, window, XCB_CONFIG_WINDOW_STACK_MODE, &above);
        xcb_flush(connection);
    }

    // What a host does when it closes the plugin's window rather than the
    // whole application: our child goes with it, as every inferior does.
    void destroyNow()
    {
        if (window == XCB_NONE)
            return;

        xcb_destroy_window(connection, window);
        xcb_flush(connection);

        window = XCB_NONE;
    }

    void resizeTo(int width, int height)
    {
        const uint32_t values[] = {(uint32_t) width, (uint32_t) height};

        xcb_configure_window(connection,
                             window,
                             XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
                             values);
        xcb_flush(connection);
    }

    bool isUp() const { return isViewable(connection, window); }

    TestGeometry geometry() const { return geometryOf(connection, window); }

    xcb_connection_t* connection = nullptr;
    xcb_window_t window = XCB_NONE;
};

// XTest against the test's own connection: the server's real pointer and
// keyboard, so what the backend sees is indistinguishable from a device. A
// binary built without XTest gets one that is never available.
struct FakeInput
{
    explicit FakeInput(xcb_connection_t* connectionToUse)
        : connection(connectionToUse)
    {
#if EACP_HAS_XTEST
        if (connection == nullptr)
            return;

        const auto* extension = xcb_get_extension_data(connection, &xcb_test_id);

        available = extension != nullptr && extension->present != 0;
        root = xcb_setup_roots_iterator(xcb_get_setup(connection)).data->root;
#endif
    }

    // A warp rather than XTest's own motion: Xwayland accepts a fake motion
    // and does nothing with it - the pointer belongs to the compositor there -
    // while WarpPointer moves it on both servers and generates the same
    // MotionNotify a hand would. It is what xdotool does for the same reason.
    void moveTo(Point rootPosition)
    {
        if (!available)
            return;

        xcb_warp_pointer(connection,
                         XCB_NONE,
                         root,
                         0,
                         0,
                         0,
                         0,
                         (int16_t) rootPosition.x,
                         (int16_t) rootPosition.y);
        xcb_flush(connection);
    }

    // XTest's own motion, which is relative when the detail is non-zero: the
    // server's virtual XTEST pointer posts it as a device would, so it is the
    // only thing here that makes an XI2 raw event - a warp makes none, which
    // is the whole reason a locked pointer is measured from one.
    void moveBy(Point delta)
    {
        fake(XCB_MOTION_NOTIFY, 1, (int16_t) delta.x, (int16_t) delta.y);
    }

    void button(uint8_t number, bool pressed)
    {
        fake(pressed ? XCB_BUTTON_PRESS : XCB_BUTTON_RELEASE, number, 0, 0);
    }

    void click(uint8_t number)
    {
        button(number, true);
        button(number, false);
    }

    // The evdev code the framework speaks, turned back into what the server
    // wants: X11 keycodes are evdev + 8.
    void key(uint32_t evdevCode, bool pressed)
    {
        fake(pressed ? XCB_KEY_PRESS : XCB_KEY_RELEASE,
             (uint8_t) (evdevCode + 8),
             0,
             0);
    }

    void fake(uint8_t type, uint8_t detail, int16_t x, int16_t y)
    {
#if EACP_HAS_XTEST
        if (!available)
            return;

        xcb_test_fake_input(
            connection, type, detail, XCB_CURRENT_TIME, root, x, y, 0);
        xcb_flush(connection);
#else
        (void) type;
        (void) detail;
        (void) x;
        (void) y;
#endif
    }

    bool available = false;
    xcb_window_t root = XCB_NONE;
    xcb_connection_t* connection = nullptr;
};

// Under Xwayland the pointer and the keyboard belong to the compositor: an X
// client's synthetic input moves the server's own idea of where the pointer is
// without the compositor ever hearing about it, so nothing is delivered to a
// window that has not grabbed - the same shape of problem as Weston's headless
// backend advertising no seat. The extension is on no other server, which
// makes it the test.
inline bool serverOwnsItsSeat(xcb_connection_t* probe)
{
    const auto reply = x11Reply(xcb_query_extension_reply(
        probe, xcb_query_extension(probe, 8, "XWAYLAND"), nullptr));

    return !(reply && reply->present != 0);
}

// Nothing to assert without a server whose seat is its own to drive; a case
// that cannot run says so once rather than failing.
inline bool canDriveTheSeat(xcb_connection_t* probe, const FakeInput& input)
{
    if (!input.available)
    {
        LOG("XTest is not available on this server: the input cases cannot "
            "synthesise a pointer or a key, and are skipped.");

        return false;
    }

    if (!serverOwnsItsSeat(probe))
    {
        LOG("This is an Xwayland server, whose pointer and keyboard the "
            "compositor owns: neither XTest nor a warp reaches a window that "
            "has not grabbed, so the input cases are skipped. Scripts/"
            "with-xvfb runs them for real, which is what CI does.");

        return false;
    }

    return true;
}
} // namespace eacp::Graphics
