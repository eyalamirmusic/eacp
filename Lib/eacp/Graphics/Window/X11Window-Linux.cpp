#include "X11Window-Linux.h"

#include "X11Connection-Linux.h"
#include "X11Input-Linux.h"

#include <xcb/xcb_icccm.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <unistd.h>

namespace eacp::Graphics
{
namespace
{
constexpr uint32_t x11NetWmStateRemove = 0;
constexpr uint32_t x11NetWmStateAdd = 1;
constexpr uint32_t x11NetWmStateToggle = 2;

constexpr uint32_t x11ClientSourceApplication = 1;

constexpr float x11AspectPrecision = 1000.f;

struct X11MotifHints
{
    uint32_t flags = 0;
    uint32_t functions = 0;
    uint32_t decorations = 0;
    int32_t inputMode = 0;
    uint32_t status = 0;
};

constexpr uint32_t x11MotifHintsFunctions = 1u << 0;
constexpr uint32_t x11MotifHintsDecorations = 1u << 1;

constexpr uint32_t x11MotifFuncResize = 1u << 1;
constexpr uint32_t x11MotifFuncMove = 1u << 2;
constexpr uint32_t x11MotifFuncMinimize = 1u << 3;
constexpr uint32_t x11MotifFuncMaximize = 1u << 4;
constexpr uint32_t x11MotifFuncClose = 1u << 5;

uint32_t x11BackgroundPixel(Color colour)
{
    auto channel = [](float value)
    { return (uint32_t) std::lround(std::clamp(value, 0.f, 1.f) * 255.f); };

    return (channel(colour.r) << 16) | (channel(colour.g) << 8) | channel(colour.b);
}

int x11PixelSize(float points, float scale)
{
    return std::max((int) std::lround(points * scale), 1);
}

int x11PixelOrigin(float points, float scale)
{
    return (int) std::lround((double) points * (double) scale);
}

int x11PointSize(int pixels, float scale)
{
    return std::max((int) std::lround((double) pixels / (double) scale), 1);
}

int x11WholePoints(float points)
{
    return std::max((int) std::lround(points), 1);
}

struct X11SizeRequest
{
    int fromWidth = 0;
    int fromHeight = 0;
    int width = 0;
    int height = 0;

    bool operator==(const X11SizeRequest&) const = default;
};

struct X11WindowNative final
    : LinuxWindowNative
    , X11WindowSurface
{
    X11WindowNative(const WindowOptions& options, WindowEvents& events)
        : state(*this, options, events)
        , borderless(options.flags.contains(WindowFlags::Borderless))
        , positionRequested(options.initialPosition.has_value())
    {
        state.unmap = [this] { unmap(); };

        onKeyboardFocus = [this](bool focused) { state.setActive(focused); };
        onConnectionLost = [this] { connectionLost(); };

        if (auto* connection = x11Connection())
            scale = connection->getScale();

        createWindow();
    }

    ~X11WindowNative() override
    {
        linuxUnbindWindow(*this);

        auto* connection = x11Connection();

        if (getWindow() == XCB_NONE || connection == nullptr)
            return;

        if (auto* seatInput = connection->getInput())
            seatInput->windowDestroyed(*this);

        connection->unregisterWindow(getWindow());

        if (connection->isConnected())
        {
            xcb_destroy_window(connection->getConnection(), getWindow());
            connection->flush();
        }

        setWindow(XCB_NONE);
    }

    void createWindow()
    {
        auto* connection = x11Connection();

        if (connection == nullptr || !connection->isConnected())
            return;

        auto* screen = connection->getScreen();

        if (screen == nullptr)
            return;

        auto* xcb = connection->getConnection();
        auto window = xcb_generate_id(xcb);

        const uint32_t values[] = {x11BackgroundPixel(state.background),
                                   connection->getWindowEventMask()};

        xcb_create_window(xcb,
                          XCB_COPY_FROM_PARENT,
                          window,
                          screen->root,
                          x11ClampPosition(pixelX()),
                          x11ClampPosition(pixelY()),
                          x11ClampSize(pixelWidth()),
                          x11ClampSize(pixelHeight()),
                          0,
                          XCB_WINDOW_CLASS_INPUT_OUTPUT,
                          screen->root_visual,
                          XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK,
                          values);

        setWindow(window);
        connection->registerWindow({window, this, nullptr});
        connection->selectPointerEvents(window);

        applyProtocols();
        applyTitle();
        applyIdentity();
        applySizeHints();
        applyMotifHints();

        connection->flush();
    }

    // Null once this window's id is dead.
    X11Connection* liveConnection() const
    {
        auto* connection = x11Connection();

        if (connection == nullptr || !connection->isConnected()
            || getWindow() == XCB_NONE)
            return nullptr;

        return connection;
    }

    void applyProtocols()
    {
        auto* connection = liveConnection();

        if (connection == nullptr)
            return;

        const auto& atoms = connection->getAtoms();

        auto deleteWindow = atoms.wmDeleteWindow;

        xcb_icccm_set_wm_protocols(connection->getConnection(),
                                   getWindow(),
                                   atoms.wmProtocols,
                                   1,
                                   &deleteWindow);
    }

    void applyTitle()
    {
        auto* connection = liveConnection();

        if (connection == nullptr)
            return;

        auto* xcb = connection->getConnection();
        const auto& atoms = connection->getAtoms();
        const auto length = (uint32_t) state.title.size();

        xcb_change_property(xcb,
                            XCB_PROP_MODE_REPLACE,
                            getWindow(),
                            atoms.netWmName,
                            atoms.utf8String,
                            8,
                            length,
                            state.title.c_str());

        xcb_change_property(xcb,
                            XCB_PROP_MODE_REPLACE,
                            getWindow(),
                            XCB_ATOM_WM_NAME,
                            XCB_ATOM_STRING,
                            8,
                            length,
                            state.title.c_str());
    }

    void applyIdentity()
    {
        auto* connection = liveConnection();

        if (connection == nullptr)
            return;

        auto* xcb = connection->getConnection();
        const auto& atoms = connection->getAtoms();

        auto wmClass = std::string {linuxDefaultAppId};
        wmClass.push_back('\0');
        wmClass += linuxDefaultAppId;
        wmClass.push_back('\0');

        xcb_icccm_set_wm_class(
            xcb, getWindow(), (uint32_t) wmClass.size(), wmClass.c_str());

        const uint32_t pid = (uint32_t) ::getpid();

        xcb_change_property(xcb,
                            XCB_PROP_MODE_REPLACE,
                            getWindow(),
                            atoms.netWmPid,
                            XCB_ATOM_CARDINAL,
                            32,
                            1,
                            &pid);

        xcb_change_property(xcb,
                            XCB_PROP_MODE_REPLACE,
                            getWindow(),
                            atoms.netWmWindowType,
                            XCB_ATOM_ATOM,
                            32,
                            1,
                            &atoms.netWmWindowTypeNormal);
    }

    void applySizeHints()
    {
        auto* connection = liveConnection();

        if (connection == nullptr)
            return;

        auto width = pixelWidth();
        auto height = pixelHeight();

        auto hints = xcb_size_hints_t {};

        if (positionRequested)
            xcb_icccm_size_hints_set_position(
                &hints, 1, (int32_t) pixelX(), (int32_t) pixelY());

        xcb_icccm_size_hints_set_size(&hints, 1, width, height);

        auto minWidth = x11PixelSize((float) state.minimumSurfaceWidth(), scale);
        auto minHeight = x11PixelSize((float) state.minimumSurfaceHeight(), scale);

        if (!state.resizable)
        {
            minWidth = width;
            minHeight = height;

            xcb_icccm_size_hints_set_max_size(&hints, width, height);
        }

        xcb_icccm_size_hints_set_min_size(&hints, minWidth, minHeight);

        if (state.aspectRatioHint && contentTop == 0.f)
        {
            const auto numerator =
                (int32_t) std::lround(state.aspectRatioHint->x * x11AspectPrecision);
            const auto denominator =
                (int32_t) std::lround(state.aspectRatioHint->y * x11AspectPrecision);

            xcb_icccm_size_hints_set_aspect(
                &hints, numerator, denominator, numerator, denominator);
        }

        xcb_icccm_set_wm_normal_hints(
            connection->getConnection(), getWindow(), &hints);
    }

    void applyMotifHints()
    {
        auto* connection = liveConnection();

        if (connection == nullptr)
            return;

        const auto& atoms = connection->getAtoms();

        if (atoms.motifWmHints == XCB_ATOM_NONE)
            return;

        auto hints = X11MotifHints {};

        if (borderless)
            hints.flags |= x11MotifHintsDecorations;

        if (!state.resizable || !state.closable || !state.miniaturizable)
        {
            hints.flags |= x11MotifHintsFunctions;
            hints.functions = x11MotifFuncMove;

            if (state.resizable)
                hints.functions |= x11MotifFuncResize | x11MotifFuncMaximize;

            if (state.miniaturizable)
                hints.functions |= x11MotifFuncMinimize;

            if (state.closable)
                hints.functions |= x11MotifFuncClose;
        }

        if (hints.flags == 0)
            return;

        xcb_change_property(connection->getConnection(),
                            XCB_PROP_MODE_REPLACE,
                            getWindow(),
                            atoms.motifWmHints,
                            atoms.motifWmHints,
                            32,
                            sizeof(X11MotifHints) / sizeof(uint32_t),
                            &hints);
    }

    void handleEvent(const xcb_generic_event_t& event) override
    {
        switch (event.response_type & ~0x80)
        {
            case XCB_MAP_NOTIFY:
                mapNotify(x11EventAs<xcb_map_notify_event_t>(event));
                break;

            case XCB_UNMAP_NOTIFY:
                unmapNotify(x11EventAs<xcb_unmap_notify_event_t>(event));
                break;

            case XCB_CONFIGURE_NOTIFY:
                configureNotify(x11EventAs<xcb_configure_notify_event_t>(event),
                                (event.response_type & 0x80) != 0);
                break;

            case XCB_REPARENT_NOTIFY:
                reparentNotify(x11EventAs<xcb_reparent_notify_event_t>(event));
                break;

            case XCB_DESTROY_NOTIFY:
                destroyNotify(x11EventAs<xcb_destroy_notify_event_t>(event));
                break;

            case XCB_EXPOSE:
                expose(x11EventAs<xcb_expose_event_t>(event));
                break;

            case XCB_FOCUS_IN:
                focusChanged(x11EventAs<xcb_focus_in_event_t>(event), true);
                break;

            case XCB_FOCUS_OUT:
                focusChanged(x11EventAs<xcb_focus_out_event_t>(event), false);
                break;

            case XCB_CLIENT_MESSAGE:
                clientMessage(x11EventAs<xcb_client_message_event_t>(event));
                break;

            case XCB_PROPERTY_NOTIFY:
                propertyNotify(x11EventAs<xcb_property_notify_event_t>(event));
                break;

            case XCB_KEY_PRESS:
            case XCB_KEY_RELEASE:
                if (auto* seatInput = getInput())
                    seatInput->keyChanged(*this,
                                          x11EventAs<xcb_key_press_event_t>(event),
                                          (event.response_type & ~0x80)
                                              == XCB_KEY_PRESS);
                break;

            case XCB_BUTTON_PRESS:
            case XCB_BUTTON_RELEASE:
                if (auto* seatInput = getInput())
                    seatInput->buttonChanged(
                        *this,
                        x11EventAs<xcb_button_press_event_t>(event),
                        (event.response_type & ~0x80) == XCB_BUTTON_PRESS);
                break;

            case XCB_MOTION_NOTIFY:
                if (auto* seatInput = getInput())
                    seatInput->pointerMoved(
                        *this, x11EventAs<xcb_motion_notify_event_t>(event));
                break;

            case XCB_ENTER_NOTIFY:
                if (auto* seatInput = getInput())
                    seatInput->pointerEntered(
                        *this, x11EventAs<xcb_enter_notify_event_t>(event));
                break;

            case XCB_LEAVE_NOTIFY:
                if (auto* seatInput = getInput())
                    seatInput->pointerLeft(
                        *this, x11EventAs<xcb_leave_notify_event_t>(event));
                break;

            default:
                break;
        }
    }

    void scaleChanged(float newScale) override
    {
        if (newScale <= 0.f || newScale == scale)
            return;

        scale = newScale;

        applySizeHints();

        if (!state.hasSystemManagedSize())
        {
            lastSizeRequest.reset();
            resizeWindowTo(x11WholePoints(contentSize.x),
                           x11WholePoints(contentSize.y));
        }

        if (contentView == nullptr)
            return;

        linuxWindowSurfaceStateChanged(*contentView);
        notifyBackingScaleChanged(*contentView);

        if (menuBarView != nullptr)
            notifyBackingScaleChanged(*menuBarView);
    }

    void sizeHintsChanged() override { applySizeHints(); }

    void mapNotify(const xcb_map_notify_event_t& event)
    {
        if (event.window != getWindow() || mapped)
            return;

        mapped = true;
        state.notifyHostVisibility(true);

        if (contentView != nullptr)
            linuxWindowSurfaceStateChanged(*contentView);

        if (state.fullScreenRequested != state.fullScreen)
            requestFullScreen(state.fullScreenRequested);
    }

    void unmapNotify(const xcb_unmap_notify_event_t& event)
    {
        if (event.window != getWindow() || !mapped)
            return;

        mapped = false;

        if (contentView != nullptr)
            linuxWindowSurfaceStateChanged(*contentView);

        state.setActive(false);
        state.notifyHostVisibility(false);
    }

    void configureNotify(const xcb_configure_notify_event_t& event, bool synthetic)
    {
        if (event.window != getWindow())
            return;

        const auto givenWidth = x11PointSize((int) event.width, scale);
        const auto givenHeight = x11PointSize((int) event.height, scale);

        auto width = givenWidth;
        auto height = givenHeight;

        state.applyConstraints(width, height, state.hasSystemManagedSize());

        if (width != givenWidth || height != givenHeight)
            askForSize({givenWidth, givenHeight, width, height});
        else
            lastSizeRequest.reset();

        state.resizeTo({(float) width, (float) height});

        updatePosition(event, synthetic);

        if (contentView != nullptr)
            linuxWindowSurfaceStateChanged(*contentView);
    }

    void askForSize(const X11SizeRequest& request)
    {
        if (lastSizeRequest == request)
            return;

        lastSizeRequest = request;

        resizeWindowTo(request.width, request.height);
    }

    void updatePosition(const xcb_configure_notify_event_t& event, bool synthetic)
    {
        if (synthetic || parentIsRoot)
        {
            reportPosition(pointsFromPixels(event.x, event.y));
            return;
        }

        updatePositionFromServer();
    }

    void updatePositionFromServer()
    {
        auto* connection = liveConnection();

        if (connection == nullptr || connection->getScreen() == nullptr)
            return;

        auto* xcb = connection->getConnection();

        auto reply = x11Reply(xcb_translate_coordinates_reply(
            xcb,
            xcb_translate_coordinates(
                xcb, getWindow(), connection->getScreen()->root, 0, 0),
            nullptr));

        if (reply == nullptr)
            return;

        reportPosition(pointsFromPixels(reply->dst_x, reply->dst_y));
    }

    Point pointsFromPixels(int x, int y) const
    {
        const auto divisor = scale > 0.f ? scale : 1.f;

        return {(float) x / divisor, (float) y / divisor};
    }

    void reportPosition(Point position)
    {
        if (position.x == state.position.x && position.y == state.position.y)
            return;

        state.setPosition(position);
    }

    void reparentNotify(const xcb_reparent_notify_event_t& event)
    {
        if (event.window != getWindow())
            return;

        auto* connection = x11Connection();
        auto* screen = connection != nullptr ? connection->getScreen() : nullptr;

        parentIsRoot = screen == nullptr || event.parent == screen->root;

        updatePositionFromServer();
    }

    void destroyNotify(const xcb_destroy_notify_event_t& event)
    {
        if (event.window != getWindow())
            return;

        if (auto* connection = x11Connection())
            connection->unregisterWindow(getWindow());

        inferiorsGone = true;

        markWindowGone();
    }

    void expose(const xcb_expose_event_t& event)
    {
        if (event.count != 0)
            return;

        auto* connection = x11Connection();

        if (connection == nullptr)
            return;

        if (auto* view = connection->findWindow(event.window).view)
            view->repaint();
    }

    void focusChanged(const xcb_focus_in_event_t& event, bool focused)
    {
        if (event.event != getWindow())
            return;

        if (auto* seatInput = getInput())
            seatInput->focusChanged(*this, event, focused);
        else
            onKeyboardFocus(focused);
    }

    void clientMessage(const xcb_client_message_event_t& event)
    {
        auto* connection = x11Connection();

        if (connection == nullptr || event.window != getWindow())
            return;

        const auto& atoms = connection->getAtoms();

        if (event.type != atoms.wmProtocols || event.format != 32)
            return;

        if (event.data.data32[0] == atoms.wmDeleteWindow)
            state.closeRequested();
    }

    void propertyNotify(const xcb_property_notify_event_t& event)
    {
        auto* connection = x11Connection();

        if (connection == nullptr || event.window != getWindow())
            return;

        if (event.atom != connection->getAtoms().netWmState)
            return;

        readWmState();
    }

    void readWmState()
    {
        auto* connection = liveConnection();

        if (connection == nullptr)
            return;

        auto* xcb = connection->getConnection();
        const auto& atoms = connection->getAtoms();

        auto reply = x11Reply(xcb_get_property_reply(
            xcb,
            xcb_get_property(
                xcb, 0, getWindow(), atoms.netWmState, XCB_ATOM_ATOM, 0, 64),
            nullptr));

        if (reply == nullptr)
            return;

        if (reply->type == XCB_ATOM_ATOM && reply->format == 32)
        {
            const auto* values =
                static_cast<const xcb_atom_t*>(xcb_get_property_value(reply.get()));
            const auto count = xcb_get_property_value_length(reply.get()) / 4;

            auto horizontal = false;
            auto vertical = false;
            auto fullScreen = false;

            for (auto i = 0; i < count; ++i)
            {
                horizontal =
                    horizontal || values[i] == atoms.netWmStateMaximizedHorz;
                vertical = vertical || values[i] == atoms.netWmStateMaximizedVert;
                fullScreen = fullScreen || values[i] == atoms.netWmStateFullscreen;
            }

            state.maximized = horizontal && vertical;
            state.fullScreen = fullScreen;
        }
        else if (reply->type == XCB_ATOM_NONE)
        {
            state.fullScreen = false;
        }
    }

    void setVisible(bool shouldBeVisible) override
    {
        if (getWindow() == XCB_NONE)
            return;

        if (shouldBeVisible)
            map();
        else
            unmap();
    }

    void map()
    {
        auto* connection = x11Connection();

        if (connection == nullptr || !connection->isConnected())
            return;

        xcb_map_window(connection->getConnection(), getWindow());
        connection->flush();
    }

    void unmap()
    {
        auto wasMapped = mapped;
        mapped = false;

        if (wasMapped)
            state.fullScreenRequested = state.fullScreen;

        if (contentView != nullptr)
            linuxWindowSurfaceStateChanged(*contentView);

        state.setActive(false);

        auto* connection = x11Connection();

        if (connection != nullptr && connection->isConnected()
            && getWindow() != XCB_NONE)
        {
            xcb_unmap_window(connection->getConnection(), getWindow());
            connection->flush();
        }

        if (wasMapped)
            state.notifyHostVisibility(false);
    }

    void setSize(Point newSize) override
    {
        if (state.hasSystemManagedSize())
            return;

        auto width = std::max((int) std::lround(newSize.x), 1);
        auto height = std::max((int) std::lround(newSize.y), 1);

        state.resizeTo({(float) width, (float) height});

        lastSizeRequest.reset();

        applySizeHints();
        resizeWindowTo(width, height);
    }

    void setTitle(const std::string& newTitle) override
    {
        state.title = newTitle;

        applyTitle();

        if (auto* connection = x11Connection())
            connection->flush();
    }

    // The xcb_window_t as a pointer; null without a live window.
    void* getHandle() override
    {
        return reinterpret_cast<void*>((uintptr_t) getWindow());
    }

    void minimize() override
    {
        auto* connection = x11Connection();

        if (connection == nullptr)
            return;

        sendRootClientMessage(connection->getAtoms().wmChangeState,
                              {XCB_ICCCM_WM_STATE_ICONIC, 0, 0, 0, 0});
    }

    void toggleMaximize() override
    {
        auto* connection = x11Connection();

        if (connection == nullptr)
            return;

        const auto& atoms = connection->getAtoms();

        sendRootClientMessage(atoms.netWmState,
                              {x11NetWmStateToggle,
                               atoms.netWmStateMaximizedHorz,
                               atoms.netWmStateMaximizedVert,
                               x11ClientSourceApplication,
                               0});
    }

    void setFullScreen(bool shouldBeFullScreen) override
    {
        state.fullScreenRequested = shouldBeFullScreen;
        requestFullScreen(shouldBeFullScreen);
    }

    void requestFullScreen(bool shouldBeFullScreen)
    {
        auto* connection = x11Connection();

        if (connection == nullptr)
            return;

        sendRootClientMessage(
            connection->getAtoms().netWmState,
            {shouldBeFullScreen ? x11NetWmStateAdd : x11NetWmStateRemove,
             connection->getAtoms().netWmStateFullscreen,
             0,
             x11ClientSourceApplication,
             0});
    }

    void sendRootClientMessage(xcb_atom_t type, const std::array<uint32_t, 5>& data)
    {
        auto* connection = x11Connection();

        if (connection == nullptr || !connection->isConnected()
            || getWindow() == XCB_NONE || type == XCB_ATOM_NONE
            || connection->getScreen() == nullptr)
            return;

        auto event = xcb_client_message_event_t {};
        event.response_type = XCB_CLIENT_MESSAGE;
        event.format = 32;
        event.window = getWindow();
        event.type = type;

        for (auto i = size_t {0}; i < data.size(); ++i)
            event.data.data32[i] = data[i];

        xcb_send_event(connection->getConnection(),
                       0,
                       connection->getScreen()->root,
                       XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY
                           | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT,
                       reinterpret_cast<const char*>(&event));

        connection->flush();
    }

    void setPosition(Point newPosition) override
    {
        LinuxWindowNative::setPosition(newPosition);

        auto* connection = liveConnection();

        if (connection == nullptr)
            return;

        const uint32_t values[] = {(uint32_t) (int32_t) x11ClampPosition(
                                       x11PixelOrigin(newPosition.x, scale)),
                                   (uint32_t) (int32_t) x11ClampPosition(
                                       x11PixelOrigin(newPosition.y, scale))};

        xcb_configure_window(connection->getConnection(),
                             getWindow(),
                             XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y,
                             values);
        connection->flush();
    }

    // In points, like everything that calls it.
    void resizeWindowTo(int width, int height)
    {
        auto* connection = liveConnection();

        if (connection == nullptr)
            return;

        const uint32_t values[] = {
            x11ClampSize(x11PixelSize((float) width, scale)),
            x11ClampSize(x11PixelSize((float) height, scale))};

        xcb_configure_window(connection->getConnection(),
                             getWindow(),
                             XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
                             values);
        connection->flush();
    }

    void setMouseLocked(bool locked) override
    {
        mouseLockIntent = locked;

        if (auto* seatInput = getInput())
            seatInput->updateMouseLock(*this);
    }

    bool isKeyPressed(uint16_t nativeKeyCode) override
    {
        if (auto* seatInput = focusedInput())
            return seatInput->isKeyPressed(nativeKeyCode);

        return false;
    }

    ModifierKeys getModifiers() override
    {
        if (auto* seatInput = focusedInput())
            return seatInput->getModifiers();

        return {};
    }

    static X11Input* getInput()
    {
        auto* connection = x11Connection();

        return connection != nullptr ? connection->getInput() : nullptr;
    }

    // Null unless this window has keyboard focus.
    X11Input* focusedInput() const
    {
        auto* seatInput = getInput();

        if (seatInput == nullptr || seatInput->getKeyboardFocus() != this)
            return nullptr;

        return seatInput;
    }

    void connectionLost() { markWindowGone(); }

    void markWindowGone()
    {
        auto wasMapped = mapped;
        mapped = false;

        if (contentView != nullptr)
            linuxWindowSurfaceStateChanged(*contentView);

        state.setActive(false);

        if (auto* seatInput = getInput())
            seatInput->windowDestroyed(*this);

        setWindow(XCB_NONE);

        if (wasMapped)
            state.notifyHostVisibility(false);
    }

    int pixelWidth() const { return x11PixelSize(contentSize.x, scale); }
    int pixelHeight() const { return x11PixelSize(contentSize.y, scale); }
    int pixelX() const { return x11PixelOrigin(state.position.x, scale); }
    int pixelY() const { return x11PixelOrigin(state.position.y, scale); }

    LinuxWindowState& getState() override { return state; }

    LinuxWindowState state;

    bool parentIsRoot = true;

    std::optional<X11SizeRequest> lastSizeRequest;

    bool borderless = false;
    bool positionRequested = false;
};
} // namespace

std::unique_ptr<LinuxWindowNative> makeX11WindowNative(const WindowOptions& options,
                                                       WindowEvents& events)
{
    return std::make_unique<X11WindowNative>(options, events);
}
} // namespace eacp::Graphics
