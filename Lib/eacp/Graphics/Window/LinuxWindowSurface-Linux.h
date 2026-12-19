#pragma once

#include "../Graphics/Keyboard.h"
#include "../Primitives/Primitives.h"
#include "../View/MouseCursor.h"
#include "../View/ViewSurfaceBackend-Linux.h"

namespace eacp::Graphics
{
class View;
struct MouseEvent;

struct LinuxWindowSurface
{
    virtual ~LinuxWindowSurface() = default;

    // Everything below the menu bar.
    Rect contentBounds() const;

    void layoutViews();

    // In the window's points. A key goes through keyFilter first.
    void dispatchMouseEvent(const MouseEvent& event);
    void dispatchKeyEvent(const KeyEvent& event);

    MouseCursor::Shape cursorShapeAt(Point position);

    // Call when `view` leaves the window.
    void forgetRoot(const View* view);

    // Kind::None while the window is headless or the connection failed.
    NativeSurfaceHandle nativeSurface;

    std::unique_ptr<ViewSurfaceBackend> viewSurfaces;

    View* contentView = nullptr;

    // The whole surface in points, menu bar included.
    Point contentSize;

    // Null when there is none.
    View* menuBarView = nullptr;

    // The menu bar's height in points, or zero.
    float contentTop = 0.f;

    // While true, a press outside the menu bar runs menuBarDismiss.
    bool menuBarModal = false;
    Callback menuBarDismiss = [] {};

    Callback layoutMenuBar = [] {};

    // Returning true keeps the key from the content view. May replace itself.
    std::function<bool(const KeyEvent&)> keyFilter;

    float scale = linuxDefaultBackingScale;
    bool mapped = false;

    // Intent only; a real pointer lock also needs keyboard focus.
    bool mouseLockIntent = false;

    std::function<void(bool)> onKeyboardFocus = [](bool) {};

    Callback onConnectionLost = [] {};

private:
    View* rootAt(Point position) const;

    View* hoverRoot = nullptr;
    View* pressRoot = nullptr;
    bool pressSwallowed = false;
};

void linuxBindWindowToContentView(View& contentView, LinuxWindowSurface& window);

// Must run before the window's own native surface is destroyed.
void linuxUnbindWindowFromContentView(View& contentView);

void linuxUnbindWindow(LinuxWindowSurface& window);

void linuxWindowSurfaceStateChanged(View& contentView);

// In the window's content points.
Point linuxViewOriginInWindow(const View& view);

// Null while `view` is in no window.
LinuxWindowSurface* linuxWindowForView(View& view);

class LinuxNativeChild
{
public:
    virtual ~LinuxNativeChild() = default;

    // The view's bounds, visibility, window or scale may have changed.
    virtual void sync() = 0;

    // The view is leaving its window, which is still alive.
    virtual void release() = 0;
};

void linuxRegisterNativeChild(View& view, LinuxNativeChild& child);
void linuxUnregisterNativeChild(View& view);

// Call after creating or moving a native child under `view`.
void linuxKeepMenuBarAbove(View& view, const NativeSurfaceHandle& created);
} // namespace eacp::Graphics
