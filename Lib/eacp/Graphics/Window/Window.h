#pragma once

#include "../Image/Image.h"
#include "../Primitives/Primitives.h"
#include "../View/View.h"
#include "SizeConstraint.h"
#include "SystemChrome.h"
#include "WindowInput.h"

namespace eacp::Graphics
{

enum class WindowFlags
{
    Borderless,
    Titled,
    Closable,
    Miniaturizable,
    Resizable,
    UnifiedTitleAndToolbar,
    FullScreen,
    FullSizeContentView,
    UtilityWindow,
    DocModalWindow,
    NonactivatingPanel,
    HUDWindow
};

// iOS. Automatic picks the text colour from the system's light or dark mode.
enum class SystemStatusBar
{
    Hidden,
    Automatic,
    LightText,
    DarkText
};

using ResizeCallback = std::function<void(int width, int height)>;
using WillResizeCallback = std::function<void(int& width, int& height)>;

// coveredHeight is in points from the window's bottom, 0 once the keyboard is
// down.
struct SoftwareKeyboardChange
{
    float coveredHeight = 0.f;
    double animationSeconds = 0.0;
};

// Every handler fires on the main thread.
struct WindowEvents
{
    std::function<void(bool isKey)> onActivationChanged = [](bool) {};

    // Desktop only. Asked when the user closes the window, before hidesOnClose
    // or onQuit applies; false leaves it open and visible, and neither runs.
    // Not asked when the Window is destroyed, and must not destroy it.
    std::function<bool()> onCloseRequested = [] { return true; };

    // Fires when the user closes a hidesOnClose window, which is then hidden,
    // not destroyed.
    std::function<void()> onHidden = [] {};

    // The new top-left in screen points. Fires for setPosition too, but not
    // for the first placement from initialPosition.
    std::function<void(Point position)> onMoved = [](auto&&) {};

    // iOS only, as the keyboard starts to move.
    std::function<void(const SoftwareKeyboardChange&)> onSoftwareKeyboardChanged =
        [](auto&&) {};

    WindowInputTap input;
};

struct WindowOptions
{
    Callback effectiveOnQuit() const;
    bool effectiveAllowsFullScreen() const;
    bool hasAspectRatio() const;

    // onWillResize, then sizeConstraint, then aspectRatio.
    SizeConstraint effectiveSizeConstraint() const;

    Point effectiveInitialSize() const;
    Point effectiveSize(Point size) const;

    std::string title = "New Window";
    int width = 640;
    int height = 400;

    // Content size in points; 0 for none.
    int minWidth = 0;
    int minHeight = 0;

    // macOS: shown behind the content before it first paints and during live
    // resize.
    std::optional<Color> backgroundColor {};

    // Closing a primary window with no onQuit quits the app.
    bool isPrimary = true;

    // Closing hides the window instead of destroying it, and onQuit never
    // fires; setVisible(true) shows it again.
    bool hidesOnClose = false;

    // Empty: Apps::quit for a primary window, otherwise nothing.
    Callback onQuit {};

    EA::Vector<WindowFlags> flags {WindowFlags::Titled,
                                   WindowFlags::Closable,
                                   WindowFlags::Miniaturizable,
                                   WindowFlags::Resizable};

    bool showTitle = true;
    bool titlebarTransparent = false;
    bool showTitlebarSeparator = true;

    // macOS, with FullSizeContentView: the window controls' inset from the
    // top-left, in points.
    std::optional<Point> trafficLightPosition {};

    // No frame, shadow or background: the content is the whole window. Wins
    // over backgroundColor and cornerRadius.
    bool transparentBackground = false;

    // Points, on macOS. Windows 11 rounds at the system radius whatever the
    // value.
    std::optional<float> cornerRadius {};

    // iOS only.
    SystemStatusBar statusBar = SystemStatusBar::Hidden;

    // iOS only.
    bool homeIndicatorAutoHidden = false;

    // iOS: edges whose system gestures take a second swipe.
    ScreenEdges deferredSystemGestureEdges {};

    // iOS: limited to those the Info.plist declares (eacp_add_app's
    // ORIENTATION).
    InterfaceOrientations supportedOrientations = InterfaceOrientations::all();

    // Content size in points, after a resize. A resize made from here calls
    // it again.
    ResizeCallback onResize {};

    // The proposed content size in points, before sizeConstraint sees it.
    WillResizeCallback onWillResize = [](int&, int&) {};

    // Asked before every size the window takes (see SizeConstraint.h).
    SizeConstraint sizeConstraint = [](const ResizeRequest& request)
    { return request.size; };

    // Locks the whole content to this width-to-height ratio, as
    // `AspectRatioLock {ratio}` does; a non-positive side locks nothing.
    std::optional<Point> aspectRatio {};

    // macOS. Unset allows full screen unless aspectRatio is set.
    std::optional<bool> allowsFullScreen {};

    // Top-left in screen points from the primary display's top-left, kept on
    // the display. Unset centres the window.
    std::optional<Point> initialPosition {};

    bool alwaysOnTop = false;

    // macOS only.
    bool visibleOnAllWorkspaces = false;

    bool showInactive = false;

    // No-op on iOS.
    bool ignoresMouseEvents = false;

    // Replaces the running app's icon; asked once, at construction. An
    // invalid Image keeps the one eacp_set_app_icon bakes in.
    std::function<Image()> applicationIcon = [] { return Image {}; };

    // Windows only. An invalid Image falls back to applicationIcon.
    std::function<Image()> altTabIcon = [] { return Image {}; };

    // Linux only. The Wayland app_id and X11 WM_CLASS: the .desktop file's name
    // without the extension. Empty takes the app's BUNDLE_ID.
    std::string appId {};
};

struct ModifierKeys;

class Window
{
public:
    Window(const WindowOptions& optionsToUse = {});

    // Declare the view before the window.
    Window(View& view, const WindowOptions& optionsToUse = {});

    ~Window();

    void setTitle(const std::string& title);
    void* getHandle();
    void* getContentViewHandle();

    // View::getWindow() then answers for the view and everything under it.
    void setContentView(View& view);

    // No-op under headless and on iOS.
    void toFront();

    // Hides without destroying: the content and the frame survive. No-op
    // under headless and on iOS.
    void setVisible(bool visible);

    // Always true on iOS.
    bool isVisible();

    // The frame's top-left, in initialPosition's space. {0, 0} on iOS.
    Point getPosition() const;

    // Not kept on the display. Fires onMoved. No-op on iOS.
    void setPosition(Point position);

    // Content size in points.
    Point getSize() const;

    // Goes through sizeConstraint as a corner resize and the minimum size, so
    // getSize may differ. Fires onResize. No-op on iOS.
    void setSize(Point size);

    // No-op under headless and on iOS.
    void minimize();

    // No-op under headless and on iOS, and on Wayland for a constrained
    // window.
    void toggleMaximize();

    // A request except on Windows: isFullScreen changes when the window does.
    // No-op under headless.
    void setFullScreen(bool shouldBeFullScreen);
    bool isFullScreen() const;

    // Main thread. Only iOS acts on these; see getSystemChromeSupport.
    void setStatusBar(SystemStatusBar statusBar);
    SystemStatusBar getStatusBar() const;

    void setHomeIndicatorAutoHidden(bool autoHidden);
    bool isHomeIndicatorAutoHidden() const;

    void setSystemGestureDeferredEdges(ScreenEdges edges);
    ScreenEdges getSystemGestureDeferredEdges() const;

    void setSupportedOrientations(InterfaceOrientations orientations);
    InterfaceOrientations getSupportedOrientations() const;

    // Empty except on iOS once the system knows.
    std::optional<InterfaceOrientation> getInterfaceOrientation() const;

    void lockOrientationToCurrent();

    // Hides and pins the cursor; motion arrives as MouseEvent::delta. Suspended
    // while the window is not key.
    void setMouseLocked(bool locked);
    bool isMouseLocked() const;

    bool isKeyPressed(uint16_t virtualKeyCode) const;
    bool isShiftPressed() const;
    bool isControlPressed() const;
    bool isAltPressed() const;
    bool isCommandPressed() const;
    ModifierKeys getModifiers() const;

    WindowEvents events;

private:
    void systemChromeChanged(bool orientationsChanged);

    WindowOptions options;

    struct ContentViewLink
    {
        ~ContentViewLink();

        void attach(View* view, Window* window);

        View* contentView = nullptr;
    };

    ContentViewLink contentLink;

    struct Native;
    Pimpl<Native> impl;
};

} // namespace eacp::Graphics
