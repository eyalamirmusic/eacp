#pragma once

#include "../Graphics/Graphics.h"
#include "KeyEvent.h"
#include "MouseEvent.h"

#include <eacp/Graphics/View/FileDrag.h>
#include <eacp/Graphics/View/MouseCursor.h>

#include <functional>
#include <memory>

namespace eacp::UI
{
template <typename T>
class SafePointer;

class ComponentHost;
class Theme;
class DragAndDropTarget;
class DragAndDropContainer;
class Gesture;

// A lightweight UI element: bounds, children, paint, and mouse events.
//
// The deliberate difference from eacp::Graphics::View is that this is *not* a
// native object. A View is an NSView on macOS and a DirectComposition visual on
// Windows -- the right weight for a window's content, a web view or a GPU
// surface, and the wrong weight for a slider. A real interface has hundreds to
// thousands of elements, and one native view apiece would pay AppKit for
// layout, tracking and hit testing on every one, and would defeat the batching
// that makes drawing them cheap in the first place.
//
// So a whole tree of these lives inside a single ComponentHost, which is one
// GPUView, and is drawn in one pass. That is the same shape JUCE uses -- one
// peer per window, lightweight components inside it -- and it is what lets a
// component cost an allocation rather than a window-server object.
//
// Coordinates are logical points, and a component's bounds are relative to its
// parent. paint() is handed a Graphics already translated to this component's
// origin and clipped to its bounds, so a paint() body only ever thinks in
// getLocalBounds().
class Component
{
    using Children = std::initializer_list<std::reference_wrapper<Component>>;

public:
    Component();
    virtual ~Component();

    Component(const Component&) = delete;
    Component& operator=(const Component&) = delete;

    void setBounds(const Rect& newBounds);

    // Bounds as fractions of the parent's local bounds, so
    // setPos({0.1f, 0.1f, 0.2f, 0.2f}) is a fifth-sized box a tenth of the way
    // in. A layout written this way survives a resize without arithmetic, which
    // is what most resized() bodies actually want.
    //
    // Does nothing while there is no parent, there being nothing to be a
    // fraction of.
    void setPos(const Rect& ratio);

    const Rect& getBounds() const;

    // The bounds with the origin moved to zero -- what to lay children out
    // against, and what paint() draws in.
    Rect getLocalBounds() const;

    float getWidth() const;
    float getHeight() const;

    // Adds `child` on top of the existing children and shows it. The child is
    // not owned: it has to outlive this component, which is what holding
    // children as members gets you for free.
    void addAndMakeVisible(Component& child);

    // The same for a whole row of them: addChildren({title, subtitle}).
    void addChildren(Children childrenToAdd);

    // Adds without showing, for a child whose visibility the caller drives.
    void addChildComponent(Component& child);

    void removeChildComponent(Component& child);

    const Vector<Component*>& getChildren() const;
    Component* getParentComponent() const;

    void setVisible(bool shouldBeVisible);
    bool isVisible() const;

    // Whether the frame draws this component at all: it and every ancestor
    // visible, in a tree that is in a host. A hidden tab page's children are
    // visible and not showing.
    bool isShowing() const;

    // Z-order among siblings. Last painted is on top, and hit testing walks the
    // same order reversed, so the two can never disagree.
    void toFront();
    void toBack();

    // Whether this component is a mouse target at all. Off by default: a panel
    // that only holds children should not swallow clicks meant for them, and
    // making that the default means a decorative component is inert without
    // anyone remembering to say so.
    void setInterceptsMouseClicks(bool shouldIntercept);
    bool getInterceptsMouseClicks() const;

    // Whether paint() may draw past this component's bounds, as
    // juce::Component::setPaintingIsUnclipped. What it draws is still cut by
    // the clip its parent was left with, and its children are still cut by
    // their own bounds. Off by default.
    void setPaintingIsUnclipped(bool shouldBeUnclipped);
    bool isPaintingUnclipped() const;

    // Shown while the pointer is over this component, and at once when it
    // already is: a tool whose pointer changes with the tool chosen does not
    // wait for the pointer to move.
    void setMouseCursor(const eacp::Graphics::MouseCursor& cursorToUse);
    const eacp::Graphics::MouseCursor& getMouseCursor() const;

    bool startFileDrag(const Vector<std::string>& paths,
                       const eacp::Graphics::FileDragOptions& options = {});

    // Says that what this component draws has changed, so paint() has to be
    // asked again before the next frame.
    //
    // It is the *only* thing that makes paint() run. A component's drawing is
    // recorded the first time and kept (see DrawList), and every later frame
    // replays what it has -- so a component that does not call this is not
    // painted, however many frames go by and however busy the rest of the tree
    // is. An animation next to it costs its own repaint and nothing more.
    //
    // What it is not: a redraw of a region. A component is the whole unit of
    // invalidation, and the frame still draws the tree -- what this decides is
    // which components have to work out what they draw, not which pixels are
    // touched.
    //
    // Moving a component does not need one. The recording is in the component's
    // own space and the frame applies its position as it replays, so a
    // component that is dragged, scrolled or laid out somewhere else replays
    // what it already has. A *resize* does need one, and setBounds does it.
    //
    // Called from inside a paint() it marks this component for the *next* frame
    // rather than being lost, which is what a component drawing something
    // derived from the frame it is in needs. What it cannot do from there is
    // bring that frame about: asking the native view to draw while it is drawing
    // is coalesced into the cycle already running, so a component that has no
    // other reason to be redrawn should post the ask (Threads::callAsync) rather
    // than make it in place.
    void repaint();

    // Whether this component still owes a paint(): true from the moment
    // repaint() is called until the frame that answers it, and true of a
    // component that has never been painted at all.
    //
    // What the tier's redrawing policy looks like from outside, and the thing to
    // read when a change is not showing up: a component that reports false after
    // a frame and still looks wrong did not ask.
    bool needsRepaint() const;

    virtual void paint(Graphics&);

    // Drawn after the children, in this component's space -- a focus ring, a
    // drag overlay, anything that has to sit above a child.
    virtual void paintOverChildren(Graphics&);

    virtual void resized();

    // Whether `localPoint` counts as inside. Rectangular by default; override
    // for a round knob, or for a component with a transparent margin that
    // should let clicks through to what is behind it.
    virtual bool hitTest(Point localPoint) const;

    virtual void mouseEnter(const MouseEvent&);
    virtual void mouseExit(const MouseEvent&);
    virtual void mouseDown(const MouseEvent&);
    virtual void mouseDrag(const MouseEvent&);
    virtual void mouseUp(const MouseEvent&);
    virtual void mouseMove(const MouseEvent&);

    // The second click of a double-click, sent to the component that took the
    // press right after its mouseUp, as juce::Component::mouseDoubleClick. The
    // press and release themselves still arrive as usual, the down carrying
    // clickCount == 2, so a component that reads clickCount in mouseDown sees
    // no change. Not sent when the release destroyed the component.
    virtual void mouseDoubleClick(const MouseEvent&);

    // Return true to consume the wheel event. Unconsumed, it carries on up the
    // tree, which is what a list needs: the pointer is over a row, and the row
    // does not scroll but the list holding it does. Returning a verdict rather
    // than forwarding by hand means a component that ignores the wheel needs no
    // code at all to let its parent have it.
    virtual bool mouseWheelMove(const MouseEvent&);

    // A trackpad pinch, event.magnifyScale being the step's zoom factor. Goes
    // where the wheel goes and, like it, up the tree until something returns
    // true.
    virtual bool mouseMagnify(const MouseEvent&);

    // A finger, unlike a pointer, is how a list is scrolled, so a press on a
    // button inside a scrolling panel may turn out to be the start of a scroll.
    // These three settle which, for touches only; a mouse press always belongs
    // to what it landed on.
    //
    // interceptsTouch is asked of every ancestor of the pressed component,
    // nearest first, when the finger goes down and on every move until the
    // gesture is settled. The first to say yes takes it: the pressed component
    // is sent mouseCancel, and the ancestor a mouseDown where the finger went
    // down followed by the drags and the release. When the finger goes down
    // the pressed component is asked as well, and a yes from anything then --
    // a list still coasting -- makes the press one that stops it rather than a
    // tap, so it moves no focus.
    //
    // claimsTouchDrag is asked of the pressed component first, on every move
    // until settled, and a yes keeps the gesture where it is -- what lets a
    // slider inside a scrolling panel still be dragged along its own axis.
    virtual bool interceptsTouch(const MouseEvent&);
    virtual bool claimsTouchDrag(const MouseEvent&);

    // The press this component was sent will get no release: something else
    // took the gesture. Put back whatever the press started.
    virtual void mouseCancel(const MouseEvent&);

    // Asks the host to call advanceAnimation once a display frame until it
    // answers false or stopAnimating is called. Does nothing outside a host.
    void startAnimating();
    void stopAnimating();
    bool isAnimating() const;

    // `seconds` since the host's clock last ticked: zero on the clock's first
    // frame, and one frame's worth for a component that starts while the clock
    // is already running. Answer whether to keep going.
    virtual bool advanceAnimation(double);

    // Whether this component can hold keyboard focus. Off by default, the same
    // way mouse interception is and for the same reason: a panel that holds an
    // editor should not be able to take the keyboard away from it by accident.
    void setWantsKeyboardFocus(bool shouldWantFocus);
    bool getWantsKeyboardFocus() const;

    // Whether this component, once focused, types text: what brings up an
    // on-screen keyboard where there is one, so a focused slider does not.
    virtual bool wantsTextInput() const;

    // Makes this the host's focused component, and asks the native view for the
    // keyboard while it is at it -- a component tree only sees a key event if the
    // one view it lives in is the window's first responder.
    //
    // Does nothing on a component that does not want focus, so the flag above is
    // the single answer to whether one can hold the keyboard rather than one of
    // two depending on how it was asked.
    void grabKeyboardFocus();

    // Gives it up, leaving the host with none. A tree with nothing focused sends
    // its keys to the root, which is what makes a shortcut work before anything
    // has been clicked.
    void giveAwayKeyboardFocus();

    bool hasKeyboardFocus() const;

    virtual void focusGained();
    virtual void focusLost();

    // Return true to consume. Unconsumed, a key carries on up the parent chain
    // exactly as the wheel does -- so a shortcut on a root works while an editor
    // deep inside it holds focus, and a component that ignores the keyboard
    // needs no code to pass one on.
    //
    // The reply matters more here than it looks: an editor consuming everything
    // it types must *not* consume the keys it ignores, or the tab that should
    // move focus and the shortcut that should reach the window die in it.
    virtual bool keyDown(const KeyEvent&);
    virtual bool keyUp(const KeyEvent&);

    // The deepest visible, intercepting component under `localPoint`, or null.
    // Front-to-back, so the topmost sibling wins.
    Component* getComponentAt(Point localPoint);

    Point localPointToRoot(Point localPoint) const;
    Point rootPointToLocal(Point rootPoint) const;

    // The host this subtree is in, or null while it is not in one -- which is
    // the normal state of a component under construction, so a caller has to
    // check rather than assume.
    ComponentHost* getHost() const;

    // What `text` would take, in points, without a paint() to ask.
    //
    // The painter is only in hand while painting, and the two places that most
    // need a width are not: laying a component out against its own text, and
    // working out which character a click landed on. Both go to the same
    // renderer the painting does, so the answer agrees with what is drawn.
    //
    // Zero while this component is not in a host, there being no font to measure
    // against.
    float measureText(std::string_view text, const Font& font) const;

    // The face's ascent, descent and leading in points, for placing text
    // against a box without a paint() in hand; all zero while this component
    // is not in a host, as measureText is.
    FontMetrics getFontMetrics(const Font& font) const;

    // The font a component with nothing to say about its own draws in: the
    // host's. Zero-initialized while there is no host.
    Font getHostFont() const;

    // The theme a component reads what it has not been told itself from: the
    // host's (ComponentHost::setTheme), and defaultTheme() while there is no
    // host. Asked for in paint(), never kept, so a theme the host is given later
    // reaches every widget the next time it paints. Theme::get falls back to
    // defaultTheme() for any key the host's does not hold.
    const Theme& getHostTheme() const;

    bool isMouseOver() const;

    // The next component after this one that would take focus, in the order
    // children were added, wrapping at the end of the tree. What Tab moves to,
    // and null when nothing in the tree wants the keyboard at all.
    Component* nextComponentWantingFocus(bool forwards = true);

    // Every component in this subtree, including this one. The demo reports it
    // next to the draw count, since the claim being tested is that the second
    // does not grow with the first.
    int countComponentsInTree() const;

    // The vector shapes this component draws. A PathShape adds itself here in
    // its constructor, so the host can find every one in the tree and rasterize
    // the dirty ones before the frame opens its render pass - which is the only
    // point in a frame where a compute pass can run. See PathShape.
    const Vector<PathShape*>& getPathShapes() const;

    // Where a drag can be dropped on this component, or null. Registered by a
    // DragAndDropTarget member in its constructor, the same way a PathShape
    // registers -- so a drag finds one by walking up from whatever the pointer
    // is over, and nothing has to be cast to find out what a component is.
    DragAndDropTarget* getDropTarget() const;

    // The nearest ancestor running drags, including this one. Null in a tree
    // that has no DragAndDropContainer in it, which is most trees.
    DragAndDropContainer* findDragContainer() const;

    // The layers this component composites, found by the host the same way and
    // for the same reason: a layer's content is rendered into a texture of its
    // own before the frame's pass opens, a pass not being able to begin inside
    // another one. See Layer, and note its ordering rule -- these are rendered
    // in the order they registered, so a layer holding another has to be
    // constructed after it.
    const Vector<Layer*>& getLayers() const;

    // The gestures watching this component, in the order they were made. A
    // Gesture member adds itself in its constructor. See Gestures.h.
    const Vector<Gesture*>& getGestures() const;

private:
    template <typename>
    friend class SafePointer;

    friend class ComponentHost;
    friend class PathShape;
    friend class Layer;
    friend class GPUComponent;
    friend class DragAndDropTarget;
    friend class DragAndDropContainer;
    friend class Gesture;

    void setDropTarget(DragAndDropTarget* target);
    void setDragContainer(DragAndDropContainer* container);

    void addPathShape(PathShape& shape);
    void removePathShape(PathShape& shape);

    void addLayer(Layer& layer);
    void removeLayer(Layer& layer);

    void addGesture(Gesture& gesture);
    void removeGesture(Gesture& gesture);

    ComponentHost* findHost() const;

    // Takes `child` out of the children. Leaving the host makes it forget every
    // pointer it holds into the child's subtree; a move to another parent in the
    // same tree only stops its animations, so a press or focus carries on.
    void unlinkChild(Component& child, bool leavesHost);

    // What a SafePointer watches: made on first ask, so a component nobody
    // points at safely costs nothing, and released as the destructor starts.
    std::weak_ptr<bool> getLifetimeToken() const;
    mutable std::shared_ptr<bool> lifetimeToken;

    // Asks the host for a frame without saying that anything this component
    // draws has changed -- what a move, a reorder or a visibility change needs,
    // all of which change the picture without changing any recording in it.
    //
    // Which is also the one place every change to a subtree passes through, so
    // it is where a Layer capturing this component, or any ancestor of it, is
    // told its texture is out of date. See Layer::setContent.
    void invalidateHost();
    void markCapturingLayersStale();

    // Every ancestor is told that something below it has to be recorded, which
    // is what lets the frame skip a clean subtree without visiting it. Stops at
    // the first that already knows: it and everything above it were marked when
    // whatever told it was marked.
    void markAncestorsDirty();

    // Whether the frame still has recording to do in this subtree. Only ever
    // true for a hidden one on its way in -- a visible subtree is recorded on
    // the frame it is marked.
    bool needsRecording() const;

    Rect bounds;

    // What paint() and paintOverChildren produced, in this component's own
    // points. Kept until repaint() says they are stale, which is the whole of
    // the tier's redrawing policy.
    DrawList paintList;
    DrawList overList;

    // Whether this component's own drawing is stale, and whether anything below
    // it is. Both start true, a component that has never painted being stale by
    // definition.
    //
    // The invariant the frame relies on: a component with either bit set has
    // descendantDirty set on every one of its ancestors. repaint() maintains it
    // going in, and the recording walk maintains it coming out -- which is why
    // that walk recomputes the second bit rather than simply clearing it.
    bool selfDirty = true;
    bool descendantDirty = true;

    Vector<Component*> children;
    Vector<PathShape*> pathShapes;
    Vector<Layer*> layers;
    Vector<Gesture*> gestures;
    Component* parent = nullptr;

    DragAndDropTarget* dropTarget = nullptr;
    DragAndDropContainer* dragContainer = nullptr;

    // The layer drawing this subtree into its texture instead of the frame, or
    // null. Set by Layer::setContent, and what tells the frame's own walk to
    // step over the subtree.
    Layer* capturingLayer = nullptr;

    // Set on a root only, by ComponentHost::setRootComponent. Everything else
    // walks up to find it, so a subtree moved between hosts needs no fixing up.
    ComponentHost* host = nullptr;

    bool visible = true;
    bool interceptsMouseClicks = false;
    bool paintingIsUnclipped = false;
    bool wantsKeyboardFocus = false;
    bool mouseOver = false;

    eacp::Graphics::MouseCursor cursor = eacp::Graphics::MouseCursor::Default;
};
} // namespace eacp::UI

#include "SafePointer.h"
