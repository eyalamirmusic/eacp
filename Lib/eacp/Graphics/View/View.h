#pragma once

#include "../Graphics/GraphicsContext.h"
#include "../Layers/Layer.h"
#include "../Graphics/Keyboard.h"
#include "MouseCursor.h"
#include "EditMenu.h"
#include "FileDrag.h"

#include <functional>
#include <optional>
#include <string>

namespace eacp::Threads
{
template <typename T>
class Async;
}

namespace eacp::Graphics
{

class Image;
class Window;

static_assert(sizeof(std::function<void(Image)>) > 0);

enum class MouseEventType
{
    Down,
    Up,
    Dragged,
    Moved,
    Entered,
    Exited,
    Wheel,
    Magnify
};

enum class MouseButton
{
    Left = 0,
    Right = 1,
    Middle = 2,
    Other = 3
};

// The right button, or on macOS also a Control-click with the left.
bool isPopupMenuClick(MouseButton button, const ModifierKeys& modifiers);

// A notched wheel always reports None; a trackpad runs Began, Changed, Ended
// while the fingers are down, then Momentum while the motion coasts.
enum class ScrollPhase
{
    None,
    Began,
    Changed,
    Ended,
    Momentum,
    MomentumEnded
};

struct MouseEvent
{
    Point pos;
    Point downPos;

    // In points, with the pointer's acceleration curve applied.
    Point delta;

    // In device counts, with no acceleration: for camera control. Equals
    // `delta` where the platform cannot report it.
    Point rawDelta;

    MouseEventType type = MouseEventType::Down;
    MouseButton button = MouseButton::Left;
    ModifierKeys modifiers;
    int clickCount = 1;
    float pressure = 1.0f;
    double timestamp = 0.0;

    // Wheel only: `delta` is in points when true, in lines when false. Positive
    // y moves content toward the start; natural scrolling is already applied.
    bool preciseScrolling = false;

    // Wheel and magnify; a magnify gesture never reports Momentum.
    ScrollPhase scrollPhase = ScrollPhase::None;

    // Magnify only: the factor this step multiplies the zoom by.
    float magnifyScale = 1.0f;

    // A finger handed as the left button to a view that does not take touches.
    bool fromTouch = false;

    bool isPopupMenu() const { return isPopupMenuClick(button, modifiers); }
};

enum class TouchPhase
{
    Began,
    Moved,
    Ended,
    Cancelled
};

// id is held from Began to Ended or Cancelled, unique among fingers that are down.
struct TouchEvent
{
    Point pos;
    Point downPos;

    int id = 0;
    TouchPhase phase = TouchPhase::Began;
    float pressure = 1.0f;

    // In points, 0 where the input has none.
    float radius = 0.f;
    int tapCount = 1;
    double timestamp = 0.0;
};

struct ViewProperties
{
    bool handlesMouseEvents = false;
    bool handlesTouchEvents = false;
    bool grabsFocusOnMouseDown = false;

    // Focusing this view raises the on-screen keyboard (Android, iOS).
    bool wantsTextInput = false;

    bool acceptsFileDrops = false;
    bool ignoresMouseEvents = false;
};

enum class NativeRenderResult
{
    Submitted,

    // Nothing was drawn: too much is still in flight on the GPU. Try again later.
    Busy,

    // Nothing was drawn: the view has no native GPU content for this target.
    Unavailable
};

class View
{
    using ChildViews = std::initializer_list<std::reference_wrapper<View>>;

public:
    View();
    virtual ~View();

    void repaint();

    // WebView content comes out blank: use renderToImageAsync. `scale` is
    // pixels per point, 0 for the view's backing scale.
    Image renderToImage(float scale = 0.0f);

    // Includes WebView content; resolves on the main thread.
    Threads::Async<Image> renderToImageAsync(float scale = 0.0f);

    // For the whole subtree, native GPU and web content included.
    void setOpacity(float opacity);
    constexpr float getOpacity() const { return opacity; }

    // Unlike opacity 0, tells the OS the subtree is gone, so a hidden WebView's
    // page is throttled. Takes effect only while every ancestor is visible.
    void setVisible(bool visible);
    constexpr bool isVisible() const { return visible; }

    void* getHandle();

    virtual void paint(Context&);

    // Content paint() cannot draw (GPU), as a straight-alpha Image of the view's
    // bounds at `scale`; invalid when there is none.
    virtual Image renderNativeContent(float scale);

    // On Apple `nativeTarget` is a CVPixelBufferRef. Returns false when the view
    // has no native GPU content.
    virtual bool renderNativeContentToTarget(void* nativeTarget, float scale);

    // The same without waiting for the GPU. `done` runs once, on any thread, when
    // the target is drawn (false after a GPU error); keep `nativeTarget` alive
    // until then. It never runs unless the result is Submitted.
    virtual NativeRenderResult renderNativeContentToTargetAsync(
        void* nativeTarget, float scale, const std::function<void(bool)>& done);

    // `done` runs on the main thread, with an invalid Image on failure.
    virtual bool hasAsyncContent() const;
    virtual void captureAsyncContent(float scale, std::function<void(Image)> done);

    virtual void mouseDown(const MouseEvent&);
    virtual void mouseUp(const MouseEvent&);
    virtual void mouseDragged(const MouseEvent&);
    virtual void mouseMoved(const MouseEvent&);
    virtual void mouseEntered(const MouseEvent&);
    virtual void mouseExited(const MouseEvent&);

    virtual void mouseWheel(const MouseEvent&);

    // Trackpad pinch, macOS and Windows only.
    virtual void mouseMagnify(const MouseEvent&);

    // Only with handlesTouchEvents; a finger stays with the view it came down
    // on. Other views get the first finger as mouse events.
    virtual void touchBegan(const TouchEvent&);
    virtual void touchMoved(const TouchEvent&);

    // Ended or Cancelled: event.phase says which.
    virtual void touchEnded(const TouchEvent&);

    // A view that overrides these keeps every key it is handed unless it calls
    // passKeyOn(); one that does not override them keeps none.
    virtual void keyDown(const KeyEvent&);
    virtual void keyUp(const KeyEvent&);

    // Only after setAcceptsFileDrops(); not called on Linux. Positions in this
    // view's points; a dropped drag gets no fileDragExit. iOS and the web pass
    // placeholder paths before the drop: Docs/Architecture.md, "Graphics".
    virtual bool fileDragEnter(const Vector<std::string>& files, Point position);
    virtual bool fileDragMove(const Vector<std::string>& files, Point position);
    virtual void fileDragExit();
    virtual void filesDropped(const Vector<std::string>& files, Point position);

    virtual void resized();

    virtual void resizeStarted();
    virtual void resizeFinished();

    // Anything sized in device pixels must be rebuilt.
    virtual void backingScaleChanged();

    // Only a view hosting an OS-placed native surface (a WebView) needs these.
    virtual void hostWindowMoved();
    virtual void hostWindowVisibilityChanged(bool);

    // Effective visibility, after setVisible here or on an ancestor.
    virtual void visibilityChanged(bool);

    // What the status bar, notch and home indicator cover, per edge. Zero on
    // desktop windows.
    Insets getSafeAreaInsets() const;

    // Called by the platform on the window's content view.
    void setSafeAreaInsets(const Insets& insets);

    virtual void safeAreaInsetsChanged();

    Rect getBounds() const;
    Rect getLocalBounds() const;

    Rect getRelativeBounds(const Rect& ratio) const;

    void setBounds(const Rect& bounds);
    void setBoundsRelative(const Rect& ratio);

    void scaleToFit();
    void scaleToFit(ChildViews views);

    // A view does not own its subviews. Destroying it removes it from its own
    // parent and leaves each subview parentless, as removeSubview would, so
    // the two can be destroyed in either order.
    void addChildren(ChildViews views);
    void addSubview(View& view);
    void removeSubview(View& view);
    void removeFromParent();

    void addLayer(Layer& layer);
    void removeLayer(Layer& layer);

    constexpr ViewProperties& getProperties() { return properties; }

    View& setHandlesMouseEvents(bool value = true);
    View& setHandlesTouchEvents(bool value = true);
    View& setGrabsFocusOnMouseDown(bool value = true);

    // Pointer input, and first-responder status on Apple, go to the view
    // beneath this one and its subviews: for an overlay that only draws.
    View& setIgnoresMouseEvents(bool value = true);

    // Applied at once when this view already has focus.
    View& setWantsTextInput(bool value = true);

    // A view that registers and then refuses a drag shows the refusal cursor.
    View& setAcceptsFileDrops(bool value = true);

    bool startFileDrag(const Vector<std::string>& paths,
                       const FileDragOptions& options = {});

    Point getMousePosition() const;

    // Safe to call from mouseMoved on every move; setting the same shape is free.
    void setMouseCursor(const MouseCursor& cursor);
    const MouseCursor& getMouseCursor() const { return currentCursor; }

    virtual View* hitTest(const Point& point);

    void dispatchMouseEvent(const MouseEvent& event);

    // Called by the platform. Returns whether a view kept the key; routing is in
    // Docs/Architecture.md, "Graphics".
    bool dispatchKeyEvent(const KeyEvent& event);

    // From inside keyDown or keyUp: the key is not this view's.
    void passKeyOn();

    // For a key this view kept and later found not to be its own. Returns whether
    // a parent kept it.
    bool passKeyToParents(const KeyEvent& event);

    // Called by the platform on the window's content view, once per changed finger.
    void dispatchTouchEvent(const TouchEvent& event);

    bool isHovering() const;

    void focus();
    bool hasFocus() const;

    // The system's menu of text edits, drawn on iOS alone; this view must have
    // focus. A menu with no actions hides the one showing.
    void showEditMenu(EditMenu menu);
    void hideEditMenu();

    // The menu's target moved, or may have.
    void updateEditMenuPosition();

    // The menu last shown and not closed since, on every platform.
    const std::optional<EditMenu>& getEditMenu() const { return editMenu; }

    // Whether a press stamped `time` found the menu open, though the system may
    // have closed it before delivering the press.
    bool wasShowingEditMenuAt(double time) const;

    // Called by the platform; `time` is on the clock of the touches' timestamps.
    void editMenuClosedBySystem(double time);
    void chooseEditAction(EditAction action);

    // The native view focused when this content view's window becomes key.
    virtual void* nativeFocusTarget();

    constexpr const Vector<View*>& getSubviews() const { return subviews; }
    constexpr const Vector<Layer*>& getLayers() const { return layers; }
    constexpr View* getParent() const { return parent; }

    // Null before Window::setContentView, inside an EmbeddedView, or once the
    // window is destroyed.
    Window* getWindow() const;

    void* getNativeLayer();

private:
    friend class Window;
    Window* ownerWindow = nullptr;

    void handleMouseEvent(const MouseEvent& event);
    bool handleKeyEvent(const KeyEvent& event);
    static bool offerKeyUpwards(View* first, const KeyEvent& event);

    void takeKeyFocus();
    bool holdsKeyFocus() const;
    void forgetKeyFocusIn(View& removed);

    View* getRoot();
    const View* getRoot() const;
    Point convertPointToDescendant(const Point& point, View* descendant);
    MouseEvent
        createLocalEvent(const MouseEvent& event, View* target, MouseEventType type);

    void clearMouseTargetsIn(View& view);

    void forwardDragOrUpToCapturedTarget(const MouseEvent& event);
    void updateHoverTracking(View* target, const MouseEvent& event);
    void dispatchHoverEvent(View* target, const MouseEvent& event);
    void dispatchExitEvent(const MouseEvent& event);
    void dispatchMouseDown(View* target, const MouseEvent& event);

    struct ActiveTouch
    {
        int id = 0;
        View* view = nullptr;
        Point downPos;
        Point lastPos;
    };

    View* touchTarget(const Point& point);
    void beginTouch(const TouchEvent& event);
    void sendTouch(View& target, const TouchEvent& event);
    void sendTouchAsMouse(const TouchEvent& event, Point previousPos);
    void forgetTouchesIn(View& removed);
    void notifySafeAreaInsetsChanged();

    void viewAdded(View& view);
    void viewRemoved(View& view);

    void presentEditMenu();
    void dismissEditMenu();
    void repositionEditMenu();

    void detachSubviews();
    void notifyVisibilityChanged(bool effectivelyVisible);

    Vector<View*> subviews;
    Vector<Layer*> layers;
    float opacity = 1.0f;
    bool visible = true;
    View* parent = nullptr;
    View* hoveredView = nullptr;
    View* mouseDownTarget = nullptr;

    View* keyFocus = nullptr;
    Vector<ActiveTouch> touches;
    Insets safeAreaInsets;

    ViewProperties properties;

    MouseCursor currentCursor = MouseCursor::Default;

    bool keyKept = false;

    std::optional<EditMenu> editMenu;
    std::optional<double> editMenuClosedAt;

    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::Graphics
