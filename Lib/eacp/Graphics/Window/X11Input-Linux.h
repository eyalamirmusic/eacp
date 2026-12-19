#pragma once

#include "LinuxInput-Linux.h"
#include "LinuxSeat-Linux.h"
#include "X11Connection-Linux.h"

namespace eacp::Graphics
{
struct X11ScrollAxis
{
    bool present = false;
    uint16_t number = 0;
    double increment = 0.0;
    double last = 0.0;
    bool hasLast = false;

    // Clicks, positive down or right; fractional from a smooth device.
    float step(double value);
};

struct X11ScrollDevice
{
    uint16_t deviceId = 0;
    X11ScrollAxis vertical;
    X11ScrollAxis horizontal;
};

// True for a button 4-7 the server emulated from a wheel valuator.
bool x11IsEmulatedWheelButton(uint32_t flags, uint32_t button);

class X11Input final : public LinuxSeat
{
public:
    explicit X11Input(X11Connection& connectionToUse);
    ~X11Input() override;

    X11Input(const X11Input&) = delete;
    X11Input& operator=(const X11Input&) = delete;

    bool isKeyPressed(uint32_t evdevCode) const override;
    Vector<uint32_t> getPressedCodes() const override;
    ModifierKeys getModifiers() const override;
    std::string characterForCode(uint32_t evdevCode) const override;

    X11WindowSurface* getKeyboardFocus() const override;
    X11WindowSurface* getPointerWindow() const override;
    Point getPointerPosition() const override;

    void refreshCursor() override;

    void xinputEvent(const xcb_generic_event_t& event);

    void cursorThemeChanged();

    void keyChanged(X11WindowSurface& window,
                    const xcb_key_press_event_t& event,
                    bool pressed);
    void focusChanged(X11WindowSurface& window,
                      const xcb_focus_in_event_t& event,
                      bool focused);
    void pointerEntered(X11WindowSurface& window,
                        const xcb_enter_notify_event_t& event);
    void pointerLeft(X11WindowSurface& window,
                     const xcb_leave_notify_event_t& event);
    void pointerMoved(X11WindowSurface& window,
                      const xcb_motion_notify_event_t& event);
    void buttonChanged(X11WindowSurface& window,
                       const xcb_button_press_event_t& event,
                       bool pressed);

    // Grabs the pointer only while the window also has keyboard focus.
    void updateMouseLock(X11WindowSurface& window);

    void windowDestroyed(X11WindowSurface& window);

private:
    void selectXkbEvents();
    void loadKeymap();
    void readServerState();
    void requestDetectableAutoRepeat();
    void handleXkbEvent(const xcb_generic_event_t& event);

    void setKeyboardFocus(X11WindowSurface* window);
    void deliverKey(uint32_t evdevCode, bool down, bool repeat);

    void setPointerWindow(X11WindowSurface* window);
    void dispatchMouse(MouseEvent event);
    void dispatchWheel(uint32_t time);
    void wheelFromButton(uint32_t button);

    void pointerEntering(X11WindowSurface& window,
                         uint8_t mode,
                         uint8_t detail,
                         Point position,
                         uint32_t time);
    void pointerLeaving(X11WindowSurface& window,
                        uint8_t mode,
                        uint8_t detail,
                        Point position,
                        uint32_t time);
    void pointerMovedTo(X11WindowSurface& window, Point position, uint32_t time);
    void buttonAction(X11WindowSurface& window,
                      uint32_t button,
                      bool pressed,
                      Point position,
                      uint32_t time);
    void dispatchMotion(Point delta, Point unaccelerated, uint32_t time);

    void setupXinput();
    void readScrollDevices();
    X11ScrollDevice* scrollDeviceFor(uint16_t sourceId);
    void selectRawMotion(bool wanted);

    void xinputCrossing(const xcb_generic_event_t& event, bool entering);
    void xinputButton(const xcb_generic_event_t& event, bool pressed);
    void xinputMotion(const xcb_generic_event_t& event);
    void rawMotion(const xcb_generic_event_t& event);

    // True when the event carried any scroll valuator, moved or not.
    bool accumulateScroll(const xcb_generic_event_t& event);

    X11WindowSurface* windowForXinputEvent(const xcb_generic_event_t& event);

    void applyCursor();
    xcb_cursor_t cursorForShape(MouseCursor::Shape shape);

    void takeFocusOnClick(X11WindowSurface& window, xcb_timestamp_t time);

    void engageMouseLock(X11WindowSurface& window);
    void disengageMouseLock();
    Point lockCentre() const;
    void warpToLockCentre();

    constexpr xcb_connection_t* xcb() const { return connection.getConnection(); }

    struct CachedCursor
    {
        MouseCursor::Shape shape = MouseCursor::Default;
        xcb_cursor_t cursor = XCB_CURSOR_NONE;
    };

    X11Connection& connection;

    int32_t deviceId = -1;

    bool detectableAutoRepeat = false;

    XkbKeyboardState keyboardState;

    X11WindowSurface* keyboardWindow = nullptr;
    xcb_timestamp_t keyTime = 0;

    X11WindowSurface* pointerWindow = nullptr;
    PointerTracker pointerState;

    CursorTracker cursor;
    Vector<CachedCursor> cursorCache;
    bool cursorHidden = false;

    WheelTracker wheel;

    X11WindowSurface* lockedWindow = nullptr;

    Vector<X11ScrollDevice> scrollDevices;

    bool rawMotionActive = false;

    bool xinput = false;
};
} // namespace eacp::Graphics
