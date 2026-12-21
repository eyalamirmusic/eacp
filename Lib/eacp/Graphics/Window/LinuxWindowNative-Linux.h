#pragma once

#include "../Graphics/Keyboard.h"
#include "LinuxWindowSurface-Linux.h"
#include "Window.h"

#include <memory>
#include <optional>
#include <string>

namespace eacp::Graphics
{
inline constexpr const char* linuxDefaultAppId = "eacp";

inline constexpr Color linuxDefaultWindowBackground = Color::gray(0.f);

class LinuxWindowMenuBar;

// Sizes are the whole surface's; the content sits below surface.contentTop.
struct LinuxWindowState
{
    LinuxWindowState(LinuxWindowSurface& surfaceToUse,
                     const WindowOptions& options,
                     WindowEvents& eventsToUse);
    ~LinuxWindowState();

    // `bounded`: the size is a ceiling (maximised, full screen), not a drag.
    void applyConstraints(int& width, int& height, bool bounded) const;

    // Silent when the size is unchanged.
    void resizeTo(Point newSize);

    Point getContentSize() const;
    Point surfaceSizeFor(Point contentSize) const;

    int minimumSurfaceWidth() const;
    int minimumSurfaceHeight() const;

    void setActive(bool nowActive);

    void setPosition(Point newPosition);

    // True while maximised or full screen.
    bool hasSystemManagedSize() const;

    void notifyHostVisibility(bool visible);

    // Hides the window or quits the app.
    void closeRequested();

    LinuxWindowSurface& surface;

    Callback unmap = [] {};

    std::string title;
    std::string appId;
    Callback quitCallback;
    ResizeCallback onResize;
    SizeConstraint sizeConstraint;
    WindowEvents* events;

    int minWidth = 0;
    int minHeight = 0;

    // Advisory; sizeConstraint enforces the shape.
    std::optional<Point> aspectRatioHint;
    bool hidesOnClose = false;
    bool resizable = true;
    bool closable = true;
    bool miniaturizable = true;
    bool transparent = false;
    Color background;

    Point position;
    bool active = false;
    bool maximized = false;

    bool fullScreen = false;
    bool fullScreenRequested = false;

    std::unique_ptr<LinuxWindowMenuBar> menuBar;
};

class LinuxWindowNative
{
public:
    virtual ~LinuxWindowNative() = default;

    virtual LinuxWindowState& getState() = 0;

    // The window system's own object; null while there is none.
    virtual void* getHandle() = 0;

    virtual void setVisible(bool visible) = 0;

    // `newSize` is content points, already constrained.
    virtual void setSize(Point newSize) = 0;

    virtual void setTitle(const std::string& title) = 0;
    virtual void minimize() = 0;
    virtual void toggleMaximize() = 0;

    // The state follows when the window system answers.
    virtual void setFullScreen(bool shouldBeFullScreen) = 0;

    virtual void setMouseLocked(bool locked) = 0;

    // `nativeKeyCode` is an evdev keycode.
    virtual bool isKeyPressed(uint16_t nativeKeyCode) = 0;
    virtual ModifierKeys getModifiers() = 0;

    virtual void setContentView(View* view);

    virtual void setPosition(Point newPosition);

    virtual void sizeHintsChanged() {}

    // Keeps the content's size; the window grows or shrinks by the difference.
    void setContentTop(float top);

    LinuxWindowSurface& getWindowSurface();

    bool isVisible();
    bool isFullScreen();
    Point getPosition();
    bool isMouseLocked();
    void* getContentViewHandle();
};

// Remembers everything and shows nothing.
std::unique_ptr<LinuxWindowNative>
    makeHeadlessWindowNative(const WindowOptions& options, WindowEvents& events);

LinuxWindowNative& linuxWindowNative(Window& window);
} // namespace eacp::Graphics
