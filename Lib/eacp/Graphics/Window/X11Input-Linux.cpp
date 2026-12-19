#include "X11Input-Linux.h"

#include "../Graphics/Keyboard-Linux.h"

#include <xcb/xfixes.h>
#include <xcb/xinput.h>
#include <xkbcommon/xkbcommon-x11.h>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wkeyword-macro"
#endif
#define explicit explicit_
#include <xcb/xkb.h>
#undef explicit
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>

namespace eacp::Graphics
{
namespace
{
constexpr uint32_t x11KeycodeOffset = 8;

constexpr uint32_t x11WheelUp = 4;
constexpr uint32_t x11WheelDown = 5;
constexpr uint32_t x11WheelLeft = 6;
constexpr uint32_t x11WheelRight = 7;

constexpr uint32_t x11XinputDeviceTableMask =
    XCB_INPUT_XI_EVENT_MASK_DEVICE_CHANGED | XCB_INPUT_XI_EVENT_MASK_HIERARCHY;

constexpr double x11Fp3232Scale = 4294967296.0;
constexpr float x11Fp1616Scale = 65536.f;

float x11Fp1616(xcb_input_fp1616_t value)
{
    return (float) value / x11Fp1616Scale;
}

double x11Fp3232(xcb_input_fp3232_t value)
{
    return (double) value.integral + (double) value.frac / x11Fp3232Scale;
}

constexpr uint16_t x11PointerGrabMask =
    XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE
    | XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_ENTER_WINDOW
    | XCB_EVENT_MASK_LEAVE_WINDOW;

struct X11XkbAnyEvent
{
    uint8_t responseType;
    uint8_t xkbType;
    uint16_t sequence;
    xcb_timestamp_t time;
    uint8_t deviceId;
};

uint32_t x11EvdevFromButton(uint8_t button)
{
    switch (button)
    {
        case 1:
            return BTN_LEFT;
        case 2:
            return BTN_MIDDLE;
        case 3:
            return BTN_RIGHT;
        default:
            return 0;
    }
}

bool x11IsWheelButton(uint32_t button)
{
    return button >= x11WheelUp && button <= x11WheelRight;
}

template <typename Visit>
void x11ForEachValuator(const uint32_t* mask, int words, Visit&& visit)
{
    auto taken = 0;

    for (auto valuator = 0; valuator < words * 32; ++valuator)
    {
        if ((mask[valuator / 32] & (1u << (valuator % 32))) == 0)
            continue;

        visit((uint16_t) valuator, taken);
        ++taken;
    }
}

// Server pixels to the window's points.
Point x11PointIn(const X11WindowSurface& window, float x, float y)
{
    const auto scale = window.scale > 0.f ? window.scale : 1.f;

    return {x / scale, y / scale};
}

template <typename Event>
Point x11EventPointIn(const X11WindowSurface& window, const Event& event)
{
    return x11PointIn(window, x11Fp1616(event.event_x), x11Fp1616(event.event_y));
}

bool x11IsRealCrossing(uint8_t mode, uint8_t detail)
{
    return mode != XCB_NOTIFY_MODE_GRAB && mode != XCB_NOTIFY_MODE_UNGRAB
           && detail != XCB_NOTIFY_DETAIL_INFERIOR;
}
} // namespace

X11Input::X11Input(X11Connection& connectionToUse)
    : connection(connectionToUse)
    , deviceId(connectionToUse.getKeyboardDeviceId())
{
    wheel.setSource(false, false);

    if (deviceId < 0)
        return;

    selectXkbEvents();
    requestDetectableAutoRepeat();
    loadKeymap();
    readServerState();

    connection.onXkbEvent = [this](const xcb_generic_event_t& event)
    { handleXkbEvent(event); };

    setupXinput();
}

X11Input::~X11Input()
{
    connection.onXkbEvent = [](const xcb_generic_event_t&) {};

    disengageMouseLock();

    if (!connection.isConnected())
        return;

    for (const auto& cached: cursorCache)
        if (cached.cursor != XCB_CURSOR_NONE)
            xcb_free_cursor(xcb(), cached.cursor);
}

void X11Input::selectXkbEvents()
{
    constexpr uint16_t events = XCB_XKB_EVENT_TYPE_NEW_KEYBOARD_NOTIFY
                                | XCB_XKB_EVENT_TYPE_MAP_NOTIFY
                                | XCB_XKB_EVENT_TYPE_STATE_NOTIFY;

    constexpr uint16_t newKeyboardDetails = XCB_XKB_NKN_DETAIL_KEYCODES;

    constexpr uint16_t mapParts =
        XCB_XKB_MAP_PART_KEY_TYPES | XCB_XKB_MAP_PART_KEY_SYMS
        | XCB_XKB_MAP_PART_MODIFIER_MAP | XCB_XKB_MAP_PART_EXPLICIT_COMPONENTS
        | XCB_XKB_MAP_PART_KEY_ACTIONS | XCB_XKB_MAP_PART_VIRTUAL_MODS
        | XCB_XKB_MAP_PART_VIRTUAL_MOD_MAP;

    constexpr uint16_t stateDetails =
        XCB_XKB_STATE_PART_MODIFIER_BASE | XCB_XKB_STATE_PART_MODIFIER_LATCH
        | XCB_XKB_STATE_PART_MODIFIER_LOCK | XCB_XKB_STATE_PART_GROUP_BASE
        | XCB_XKB_STATE_PART_GROUP_LATCH | XCB_XKB_STATE_PART_GROUP_LOCK;

    auto details = xcb_xkb_select_events_details_t {};
    details.affectNewKeyboard = newKeyboardDetails;
    details.newKeyboardDetails = newKeyboardDetails;
    details.affectState = stateDetails;
    details.stateDetails = stateDetails;

    xcb_xkb_select_events_aux(xcb(),
                              (xcb_xkb_device_spec_t) deviceId,
                              events,
                              0,
                              0,
                              mapParts,
                              mapParts,
                              &details);
}

void X11Input::requestDetectableAutoRepeat()
{
    constexpr uint32_t flag = XCB_XKB_PER_CLIENT_FLAG_DETECTABLE_AUTO_REPEAT;

    auto reply = x11Reply(xcb_xkb_per_client_flags_reply(
        xcb(),
        xcb_xkb_per_client_flags(
            xcb(), (xcb_xkb_device_spec_t) deviceId, flag, flag, 0, 0, 0),
        nullptr));

    if (reply == nullptr)
        return;

    detectableAutoRepeat = (reply->value & flag) != 0;

    if (!detectableAutoRepeat)
        LOG("X11: the server would not turn on detectable auto-repeat, so a "
            "held key arrives as release/press pairs and KeyEvent::isRepeat "
            "will read false on every one of them.");
}

void X11Input::loadKeymap()
{
    auto* newKeymap = xkb_x11_keymap_new_from_device(
        keyboardState.getContext(), xcb(), deviceId, XKB_KEYMAP_COMPILE_NO_FLAGS);

    if (newKeymap == nullptr)
        return;

    keyboardState.setKeymap(newKeymap);
}

void X11Input::readServerState()
{
    auto reply = x11Reply(xcb_xkb_get_state_reply(
        xcb(), xcb_xkb_get_state(xcb(), (xcb_xkb_device_spec_t) deviceId), nullptr));

    if (reply == nullptr)
        return;

    keyboardState.setModifiers(
        reply->baseMods, reply->latchedMods, reply->lockedMods, reply->lockedGroup);
}

void X11Input::handleXkbEvent(const xcb_generic_event_t& event)
{
    const auto& any = x11EventAs<X11XkbAnyEvent>(event);

    if ((int32_t) any.deviceId != deviceId)
        return;

    switch (any.xkbType)
    {
        case XCB_XKB_NEW_KEYBOARD_NOTIFY:
        case XCB_XKB_MAP_NOTIFY:
            loadKeymap();
            readServerState();
            break;

        case XCB_XKB_STATE_NOTIFY:
        {
            const auto& state = x11EventAs<xcb_xkb_state_notify_event_t>(event);

            keyboardState.setModifiers(state.baseMods,
                                       state.latchedMods,
                                       state.lockedMods,
                                       state.lockedGroup);
            break;
        }

        default:
            break;
    }
}

void X11Input::keyChanged(X11WindowSurface& window,
                          const xcb_key_press_event_t& event,
                          bool pressed)
{
    if (keyboardWindow != &window)
        return;

    if (event.detail < x11KeycodeOffset)
        return;

    const auto code = (uint32_t) event.detail - x11KeycodeOffset;

    keyTime = event.time;

    const auto isRepeat = pressed && keyboardState.isPressed(code);

    keyboardState.setPressed(code, pressed);

    deliverKey(code, pressed, isRepeat);
}

void X11Input::deliverKey(uint32_t code, bool down, bool isRepeat)
{
    if (keyboardWindow == nullptr || keyboardWindow->contentView == nullptr)
        return;

    auto event = KeyEvent {};
    event.keyCode = linuxKeyCodeFromEvdev(code);
    event.type = down ? KeyEventType::Down : KeyEventType::Up;
    event.modifiers = getModifiers();
    event.isRepeat = isRepeat;
    event.timestamp = linuxTimestamp(keyTime);
    event.characters = keyboardState.textForKey(code);
    event.charactersIgnoringModifiers = keyboardState.plainTextForKey(code);

    keyboardWindow->dispatchKeyEvent(event);
}

void X11Input::focusChanged(X11WindowSurface& window,
                            const xcb_focus_in_event_t& event,
                            bool focused)
{
    if (event.mode == XCB_NOTIFY_MODE_GRAB || event.mode == XCB_NOTIFY_MODE_UNGRAB
        || event.detail == XCB_NOTIFY_DETAIL_POINTER)
        return;

    const auto onInferior = event.detail == XCB_NOTIFY_DETAIL_VIRTUAL
                            || event.detail == XCB_NOTIFY_DETAIL_NONLINEAR_VIRTUAL;

    if (focused && !onInferior)
        setKeyboardFocus(&window);
    else if (keyboardWindow == &window)
        setKeyboardFocus(nullptr);
}

void X11Input::setKeyboardFocus(X11WindowSurface* window)
{
    if (keyboardWindow == window)
        return;

    auto* previous = keyboardWindow;
    keyboardWindow = window;

    keyboardState.clearPressed();

    // onKeyboardFocus may destroy the window.
    if (previous != nullptr)
    {
        if (lockedWindow == previous)
            disengageMouseLock();

        previous->onKeyboardFocus(false);
    }

    if (auto* gained = keyboardWindow; gained != nullptr && gained == window)
    {
        gained->onKeyboardFocus(true);

        if (keyboardWindow == gained)
            updateMouseLock(*gained);
    }
}

void X11Input::pointerEntered(X11WindowSurface& window,
                              const xcb_enter_notify_event_t& event)
{
    pointerEntering(window,
                    event.mode,
                    event.detail,
                    x11PointIn(window, event.event_x, event.event_y),
                    event.time);
}

void X11Input::pointerEntering(X11WindowSurface& window,
                               uint8_t mode,
                               uint8_t detail,
                               Point position,
                               uint32_t time)
{
    if (!x11IsRealCrossing(mode, detail))
        return;

    setPointerWindow(&window);
    pointerState.setPosition(position);

    cursor.setHidden(lockedWindow == &window);

    refreshCursor();
    applyCursor();

    auto moved = MouseEvent {};
    moved.type = MouseEventType::Moved;
    moved.pos = pointerState.getPosition();
    moved.modifiers = getModifiers();
    moved.timestamp = linuxTimestamp(time);

    dispatchMouse(moved);
}

void X11Input::pointerLeft(X11WindowSurface& window,
                           const xcb_leave_notify_event_t& event)
{
    pointerLeaving(window,
                   event.mode,
                   event.detail,
                   x11PointIn(window, event.event_x, event.event_y),
                   event.time);
}

void X11Input::pointerLeaving(
    X11WindowSurface& window, uint8_t mode, uint8_t detail, Point, uint32_t time)
{
    if (pointerWindow != &window || !x11IsRealCrossing(mode, detail))
        return;

    if (window.contentView != nullptr)
    {
        auto exited = MouseEvent {};
        exited.type = MouseEventType::Exited;
        exited.pos = pointerState.getPosition();
        exited.modifiers = getModifiers();
        exited.timestamp = linuxTimestamp(time);

        window.dispatchMouseEvent(exited);
    }

    setPointerWindow(nullptr);
}

void X11Input::pointerMoved(X11WindowSurface& window,
                            const xcb_motion_notify_event_t& event)
{
    pointerMovedTo(
        window, x11PointIn(window, event.event_x, event.event_y), event.time);
}

void X11Input::pointerMovedTo(X11WindowSurface& window, Point moved, uint32_t time)
{
    if (pointerWindow != &window)
        setPointerWindow(&window);

    auto delta = Point {};

    if (lockedWindow == &window)
    {
        const auto centre = lockCentre();

        delta = {moved.x - centre.x, moved.y - centre.y};

        if (delta.x == 0.f && delta.y == 0.f)
            return;

        warpToLockCentre();

        if (rawMotionActive)
            return;
    }
    else
    {
        const auto previous = pointerState.getPosition();

        delta = {moved.x - previous.x, moved.y - previous.y};
        pointerState.setPosition(moved);
    }

    dispatchMotion(delta, delta, time);
}

void X11Input::dispatchMotion(Point delta, Point unaccelerated, uint32_t time)
{
    auto dispatched = MouseEvent {};
    dispatched.pos = pointerState.getPosition();
    dispatched.delta = delta;
    dispatched.rawDelta = unaccelerated;
    dispatched.button = pointerState.getHeldButton();
    dispatched.modifiers = getModifiers();
    dispatched.clickCount = pointerState.getClickCount();
    dispatched.timestamp = linuxTimestamp(time);

    dispatched.type = pointerState.isButtonHeld() ? MouseEventType::Dragged
                                                  : MouseEventType::Moved;

    dispatchMouse(dispatched);
    refreshCursor();
}

void X11Input::buttonChanged(X11WindowSurface& window,
                             const xcb_button_press_event_t& event,
                             bool pressed)
{
    buttonAction(window,
                 event.detail,
                 pressed,
                 x11PointIn(window, event.event_x, event.event_y),
                 event.time);
}

void X11Input::buttonAction(X11WindowSurface& window,
                            uint32_t button,
                            bool pressed,
                            Point position,
                            uint32_t time)
{
    if (pointerWindow != &window)
        setPointerWindow(&window);

    if (lockedWindow != &window)
        pointerState.setPosition(position);

    if (x11IsWheelButton(button))
    {
        if (pressed)
        {
            wheelFromButton(button);
            dispatchWheel(time);
        }

        return;
    }

    if (pressed)
        takeFocusOnClick(window, time);

    const auto code = x11EvdevFromButton((uint8_t) button);

    if (code == 0)
        return;

    auto dispatched = MouseEvent {};
    dispatched.pos = pointerState.getPosition();
    dispatched.button = linuxButtonFromEvdev(code);
    dispatched.modifiers = getModifiers();
    dispatched.timestamp = linuxTimestamp(time);

    if (pressed)
    {
        dispatched.type = MouseEventType::Down;
        dispatched.clickCount = pointerState.pressed(dispatched.button, time);
    }
    else
    {
        pointerState.released();

        dispatched.type = MouseEventType::Up;
        dispatched.clickCount = pointerState.getClickCount();
    }

    dispatchMouse(dispatched);
}

void X11Input::wheelFromButton(uint32_t button)
{
    switch (button)
    {
        case x11WheelUp:
            wheel.addNotches({0.f, 1.f});
            break;
        case x11WheelDown:
            wheel.addNotches({0.f, -1.f});
            break;
        case x11WheelLeft:
            wheel.addNotches({1.f, 0.f});
            break;
        case x11WheelRight:
            wheel.addNotches({-1.f, 0.f});
            break;
        default:
            break;
    }
}

void X11Input::dispatchWheel(uint32_t time)
{
    if (!wheel.isPending())
        return;

    auto event = MouseEvent {};
    event.type = MouseEventType::Wheel;
    event.pos = pointerState.getPosition();
    event.downPos = event.pos;
    event.modifiers = getModifiers();
    event.preciseScrolling = wheel.isPrecise();
    event.timestamp = linuxTimestamp(time);
    event.delta = wheel.getDelta();

    wheel.endFrame();

    if (pointerWindow == nullptr || pointerWindow->contentView == nullptr)
        return;

    if (event.delta.x != 0.f || event.delta.y != 0.f)
        pointerWindow->dispatchMouseEvent(event);
}

void X11Input::dispatchMouse(MouseEvent event)
{
    if (pointerWindow == nullptr || pointerWindow->contentView == nullptr)
        return;

    event.downPos = event.type == MouseEventType::Wheel
                        ? event.pos
                        : pointerState.getDownPosition();

    pointerWindow->dispatchMouseEvent(event);
}

void X11Input::setPointerWindow(X11WindowSurface* window)
{
    if (pointerWindow == window)
        return;

    if (cursor.setHidden(false))
        applyCursor();

    pointerWindow = window;
}

void X11Input::refreshCursor()
{
    if (lockedWindow != nullptr || pointerWindow == nullptr
        || pointerWindow->contentView == nullptr)
        return;

    auto shape = pointerWindow->cursorShapeAt(pointerState.getPosition());

    if (cursor.setShape(shape))
        applyCursor();
}

void X11Input::applyCursor()
{
    if (pointerWindow == nullptr || pointerWindow->getWindow() == XCB_NONE
        || !connection.isConnected())
        return;

    const auto window = pointerWindow->getWindow();

    if (cursor.isHidden() != cursorHidden)
    {
        cursorHidden = cursor.isHidden();

        if (cursorHidden)
            xcb_xfixes_hide_cursor(xcb(), window);
        else
            xcb_xfixes_show_cursor(xcb(), window);
    }

    if (!cursorHidden)
    {
        const uint32_t shape = cursorForShape(cursor.getShape());
        xcb_change_window_attributes(xcb(), window, XCB_CW_CURSOR, &shape);
    }

    connection.flush();
}

void X11Input::cursorThemeChanged()
{
    if (!connection.isConnected())
        return;

    for (const auto& cached: cursorCache)
        if (cached.cursor != XCB_CURSOR_NONE)
            xcb_free_cursor(xcb(), cached.cursor);

    cursorCache.clear();

    applyCursor();
}

xcb_cursor_t X11Input::cursorForShape(MouseCursor::Shape shape)
{
    for (const auto& cached: cursorCache)
        if (cached.shape == shape)
            return cached.cursor;

    auto loaded = xcb_cursor_t {XCB_CURSOR_NONE};

    if (auto* context = connection.getCursorContext())
    {
        for (const auto* name: linuxCursorNames(shape))
        {
            loaded = xcb_cursor_load_cursor(context, name);

            if (loaded != XCB_CURSOR_NONE)
                break;
        }
    }

    cursorCache.add({shape, loaded});

    return loaded;
}

void X11Input::takeFocusOnClick(X11WindowSurface& window, xcb_timestamp_t time)
{
    if (keyboardWindow == &window || !window.mapped || window.getWindow() == XCB_NONE
        || !connection.isConnected())
        return;

    xcb_set_input_focus(xcb(), XCB_INPUT_FOCUS_PARENT, window.getWindow(), time);
    connection.flush();
}

void X11Input::updateMouseLock(X11WindowSurface& window)
{
    const auto wanted =
        window.mouseLockIntent && keyboardWindow == &window && window.mapped;

    if (wanted)
        engageMouseLock(window);
    else if (lockedWindow == &window)
        disengageMouseLock();
}

void X11Input::engageMouseLock(X11WindowSurface& window)
{
    if (lockedWindow != nullptr || window.getWindow() == XCB_NONE
        || !connection.isConnected())
        return;

    auto reply =
        x11Reply(xcb_grab_pointer_reply(xcb(),
                                        xcb_grab_pointer(xcb(),
                                                         0,
                                                         window.getWindow(),
                                                         x11PointerGrabMask,
                                                         XCB_GRAB_MODE_ASYNC,
                                                         XCB_GRAB_MODE_ASYNC,
                                                         window.getWindow(),
                                                         XCB_CURSOR_NONE,
                                                         XCB_CURRENT_TIME),
                                        nullptr));

    if (reply == nullptr)
        return;

    const auto granted = reply->status == XCB_GRAB_STATUS_SUCCESS;

    if (!granted)
        return;

    lockedWindow = &window;

    setPointerWindow(&window);
    selectRawMotion(true);

    cursor.setHidden(true);
    applyCursor();

    warpToLockCentre();
}

void X11Input::disengageMouseLock()
{
    if (lockedWindow == nullptr)
        return;

    lockedWindow = nullptr;

    selectRawMotion(false);

    if (connection.isConnected())
        xcb_ungrab_pointer(xcb(), XCB_CURRENT_TIME);

    if (cursor.setHidden(false))
        applyCursor();
    else if (connection.isConnected())
        connection.flush();
}

Point X11Input::lockCentre() const
{
    if (lockedWindow == nullptr)
        return {};

    return {std::floor(lockedWindow->contentSize.x / 2.f),
            std::floor(lockedWindow->contentSize.y / 2.f)};
}

void X11Input::warpToLockCentre()
{
    if (lockedWindow == nullptr || !connection.isConnected())
        return;

    const auto centre = lockCentre();
    const auto scale = lockedWindow->scale > 0.f ? lockedWindow->scale : 1.f;

    xcb_warp_pointer(xcb(),
                     XCB_NONE,
                     lockedWindow->getWindow(),
                     0,
                     0,
                     0,
                     0,
                     (int16_t) std::lround(centre.x * scale),
                     (int16_t) std::lround(centre.y * scale));
    connection.flush();
}

float X11ScrollAxis::step(double value)
{
    const auto previous = last;
    const auto seen = hasLast;

    last = value;
    hasLast = true;

    if (!seen || increment == 0.0)
        return 0.f;

    return (float) ((value - previous) / increment);
}

bool x11IsEmulatedWheelButton(uint32_t flags, uint32_t button)
{
    return (flags & XCB_INPUT_POINTER_EVENT_FLAGS_POINTER_EMULATED) != 0
           && x11IsWheelButton(button);
}

void X11Input::setupXinput()
{
    if (!connection.isXinputAvailable() || connection.getScreen() == nullptr)
        return;

    xinput = true;

    connection.selectXinputEvents(connection.getScreen()->root,
                                  XCB_INPUT_DEVICE_ALL,
                                  x11XinputDeviceTableMask);

    readScrollDevices();
}

void X11Input::readScrollDevices()
{
    scrollDevices.clear();

    if (!xinput || !connection.isConnected())
        return;

    auto reply = x11Reply(xcb_input_xi_query_device_reply(
        xcb(), xcb_input_xi_query_device(xcb(), XCB_INPUT_DEVICE_ALL), nullptr));

    if (reply == nullptr)
        return;

    auto devices = xcb_input_xi_query_device_infos_iterator(reply.get());

    for (; devices.rem > 0; xcb_input_xi_device_info_next(&devices))
    {
        auto found = X11ScrollDevice {devices.data->deviceid, {}, {}};
        auto classes = xcb_input_xi_device_info_classes_iterator(devices.data);

        for (; classes.rem > 0; xcb_input_device_class_next(&classes))
        {
            if (classes.data->type != XCB_INPUT_DEVICE_CLASS_TYPE_SCROLL)
                continue;

            const auto& scroll =
                *reinterpret_cast<const xcb_input_scroll_class_t*>(classes.data);

            auto& axis = scroll.scroll_type == XCB_INPUT_SCROLL_TYPE_HORIZONTAL
                             ? found.horizontal
                             : found.vertical;

            axis = {true, scroll.number, x11Fp3232(scroll.increment), 0.0, false};
        }

        if (found.vertical.present || found.horizontal.present)
            scrollDevices.add(found);
    }
}

X11ScrollDevice* X11Input::scrollDeviceFor(uint16_t sourceId)
{
    for (auto& device: scrollDevices)
        if (device.deviceId == sourceId)
            return &device;

    return nullptr;
}

void X11Input::selectRawMotion(bool wanted)
{
    if (!xinput || rawMotionActive == wanted || connection.getScreen() == nullptr)
        return;

    rawMotionActive = wanted;

    connection.selectXinputEvents(connection.getScreen()->root,
                                  XCB_INPUT_DEVICE_ALL_MASTER,
                                  wanted ? XCB_INPUT_XI_EVENT_MASK_RAW_MOTION : 0);
    connection.flush();
}

void X11Input::xinputEvent(const xcb_generic_event_t& event)
{
    switch (x11EventAs<xcb_ge_generic_event_t>(event).event_type)
    {
        case XCB_INPUT_MOTION:
            xinputMotion(event);
            break;

        case XCB_INPUT_BUTTON_PRESS:
            xinputButton(event, true);
            break;

        case XCB_INPUT_BUTTON_RELEASE:
            xinputButton(event, false);
            break;

        case XCB_INPUT_ENTER:
            xinputCrossing(event, true);
            break;

        case XCB_INPUT_LEAVE:
            xinputCrossing(event, false);
            break;

        case XCB_INPUT_RAW_MOTION:
            rawMotion(event);
            break;

        case XCB_INPUT_DEVICE_CHANGED:
        case XCB_INPUT_HIERARCHY:
            readScrollDevices();
            break;

        default:
            break;
    }
}

X11WindowSurface* X11Input::windowForXinputEvent(const xcb_generic_event_t& event)
{
    const auto& device = x11EventAs<xcb_input_button_press_event_t>(event);

    return connection.findWindow(device.event).windowSurface;
}

void X11Input::xinputMotion(const xcb_generic_event_t& event)
{
    auto* window = windowForXinputEvent(event);

    if (window == nullptr)
        return;

    const auto& motion = x11EventAs<xcb_input_motion_event_t>(event);

    if (pointerWindow != window)
        setPointerWindow(window);

    const auto carriedScroll = accumulateScroll(event);

    if (carriedScroll)
        dispatchWheel(motion.time);

    const auto moved = x11EventPointIn(*window, motion);
    const auto here = pointerState.getPosition();

    if (carriedScroll && moved.x == here.x && moved.y == here.y)
        return;

    pointerMovedTo(*window, moved, motion.time);
}

void X11Input::xinputButton(const xcb_generic_event_t& event, bool pressed)
{
    auto* window = windowForXinputEvent(event);

    if (window == nullptr)
        return;

    const auto& button = x11EventAs<xcb_input_button_press_event_t>(event);

    if (x11IsEmulatedWheelButton(button.flags, button.detail))
        return;

    buttonAction(*window,
                 button.detail,
                 pressed,
                 x11EventPointIn(*window, button),
                 button.time);
}

void X11Input::xinputCrossing(const xcb_generic_event_t& event, bool entering)
{
    const auto& crossing = x11EventAs<xcb_input_enter_event_t>(event);

    auto* window = connection.findWindow(crossing.event).windowSurface;

    if (window == nullptr)
        return;

    const auto position = x11EventPointIn(*window, crossing);

    if (entering)
        pointerEntering(
            *window, crossing.mode, crossing.detail, position, crossing.time);
    else
        pointerLeaving(
            *window, crossing.mode, crossing.detail, position, crossing.time);
}

void X11Input::rawMotion(const xcb_generic_event_t& event)
{
    if (lockedWindow == nullptr)
        return;

    const auto& raw = x11EventAs<xcb_input_raw_motion_event_t>(event);

    const auto* mask = xcb_input_raw_button_press_valuator_mask(&raw);
    const auto words = xcb_input_raw_button_press_valuator_mask_length(&raw);
    const auto* accelerated = xcb_input_raw_button_press_axisvalues(&raw);
    const auto* device = xcb_input_raw_button_press_axisvalues_raw(&raw);

    auto delta = Point {};
    auto unaccelerated = Point {};

    x11ForEachValuator(mask,
                       words,
                       [&](uint16_t valuator, int index)
                       {
                           if (valuator == 0)
                           {
                               delta.x = (float) x11Fp3232(accelerated[index]);
                               unaccelerated.x = (float) x11Fp3232(device[index]);
                           }
                           else if (valuator == 1)
                           {
                               delta.y = (float) x11Fp3232(accelerated[index]);
                               unaccelerated.y = (float) x11Fp3232(device[index]);
                           }
                       });

    if (delta.x == 0.f && delta.y == 0.f && unaccelerated.x == 0.f
        && unaccelerated.y == 0.f)
        return;

    const auto scale = lockedWindow->scale > 0.f ? lockedWindow->scale : 1.f;

    dispatchMotion({delta.x / scale, delta.y / scale},
                   {unaccelerated.x / scale, unaccelerated.y / scale},
                   raw.time);
}

bool X11Input::accumulateScroll(const xcb_generic_event_t& event)
{
    const auto& motion = x11EventAs<xcb_input_motion_event_t>(event);

    auto* device = scrollDeviceFor(motion.sourceid);

    if (device == nullptr)
        return false;

    const auto* mask = xcb_input_button_press_valuator_mask(&motion);
    const auto words = xcb_input_button_press_valuator_mask_length(&motion);
    const auto* values = xcb_input_button_press_axisvalues(&motion);

    auto carried = false;

    x11ForEachValuator(
        mask,
        words,
        [&](uint16_t valuator, int index)
        {
            const auto value = x11Fp3232(values[index]);

            if (device->vertical.present && valuator == device->vertical.number)
            {
                carried = true;
                wheel.addNotches({0.f, -device->vertical.step(value)});
            }
            else if (device->horizontal.present
                     && valuator == device->horizontal.number)
            {
                carried = true;
                wheel.addNotches({-device->horizontal.step(value), 0.f});
            }
        });

    return carried;
}

bool X11Input::isKeyPressed(uint32_t evdevCode) const
{
    return keyboardState.isPressed(evdevCode);
}

Vector<uint32_t> X11Input::getPressedCodes() const
{
    return keyboardState.getPressedCodes();
}

ModifierKeys X11Input::getModifiers() const
{
    return keyboardState.getModifiers();
}

std::string X11Input::characterForCode(uint32_t evdevCode) const
{
    return keyboardState.plainTextForKey(evdevCode);
}

X11WindowSurface* X11Input::getKeyboardFocus() const
{
    return keyboardWindow;
}

X11WindowSurface* X11Input::getPointerWindow() const
{
    return pointerWindow;
}

Point X11Input::getPointerPosition() const
{
    return pointerState.getPosition();
}

void X11Input::windowDestroyed(X11WindowSurface& window)
{
    if (lockedWindow == &window)
        disengageMouseLock();

    if (keyboardWindow == &window)
    {
        keyboardState.clearPressed();
        keyboardWindow = nullptr;
    }

    if (pointerWindow == &window)
        setPointerWindow(nullptr);
}
} // namespace eacp::Graphics
