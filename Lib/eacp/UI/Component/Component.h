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

class CanvasPainter;
class ComponentHost;
class Theme;
class DragAndDropTarget;
class DragAndDropContainer;
class Gesture;

// Not a native view: a whole tree lives in one ComponentHost. Bounds are in
// points, relative to the parent; paint() draws in getLocalBounds(), clipped.
class Component
{
    using Children = std::initializer_list<std::reference_wrapper<Component>>;

public:
    Component();
    virtual ~Component();

    Component(const Component&) = delete;
    Component& operator=(const Component&) = delete;

    void setBounds(const Rect& newBounds);

    // Bounds as fractions of the parent's local bounds. Does nothing without a
    // parent.
    void setPos(const Rect& ratio);

    const Rect& getBounds() const;

    Rect getLocalBounds() const;

    float getWidth() const;
    float getHeight() const;

    // On top, and shown. Not owned: `child` must outlive this component.
    void addAndMakeVisible(Component& child);

    void addChildren(Children childrenToAdd);

    void addChildComponent(Component& child);

    void removeChildComponent(Component& child);

    const Vector<Component*>& getChildren() const;
    Component* getParentComponent() const;

    void setVisible(bool shouldBeVisible);
    bool isVisible() const;

    // It and every ancestor visible, in a hosted tree.
    bool isShowing() const;

    void toFront();
    void toBack();

    // Off by default.
    void setInterceptsMouseClicks(bool shouldIntercept);
    bool getInterceptsMouseClicks() const;

    // paint() may draw past the bounds, still cut by the parent's clip. Off by
    // default.
    void setPaintingIsUnclipped(bool shouldBeUnclipped);
    bool isPaintingUnclipped() const;

    // paint() draws on a GPU canvas of the component's own size, which cuts
    // whatever falls outside the bounds, setPaintingIsUnclipped or not; see the
    // README's "Painting on a canvas". Off by default. Not from inside paint().
    void setPaintedOnCanvas(bool shouldUseCanvas);
    bool isPaintedOnCanvas() const;

    // Applies at once if the pointer is already over this component.
    void setMouseCursor(const eacp::Graphics::MouseCursor& cursorToUse);
    const eacp::Graphics::MouseCursor& getMouseCursor() const;

    bool startFileDrag(const Vector<std::string>& paths,
                       const eacp::Graphics::FileDragOptions& options = {});

    // The only thing that makes paint() run again; a move does not need it.
    // From inside paint() it marks the next frame but does not request one.
    void repaint();

    // True from repaint() until the frame that paints it, and before the first.
    bool needsRepaint() const;

    virtual void paint(Graphics&);

    virtual void paintOverChildren(Graphics&);

    virtual void resized();

    // Rectangular by default.
    virtual bool hitTest(Point localPoint) const;

    virtual void mouseEnter(const MouseEvent&);
    virtual void mouseExit(const MouseEvent&);
    virtual void mouseDown(const MouseEvent&);
    virtual void mouseDrag(const MouseEvent&);
    virtual void mouseUp(const MouseEvent&);
    virtual void mouseMove(const MouseEvent&);

    // After the second click's mouseUp, which arrives as usual.
    virtual void mouseDoubleClick(const MouseEvent&);

    // True consumes it; otherwise it goes to the parent.
    virtual bool mouseWheelMove(const MouseEvent&);

    // event.magnifyScale is the step's zoom factor. Bubbles as the wheel does.
    virtual bool mouseMagnify(const MouseEvent&);

    // Touch only; see README.md, "Touch interception".
    virtual bool interceptsTouch(const MouseEvent&);
    virtual bool claimsTouchDrag(const MouseEvent&);

    // The press will get no release; undo what it started.
    virtual void mouseCancel(const MouseEvent&);

    // Asks the host to call advanceAnimation once a display frame until it
    // answers false or stopAnimating is called. Does nothing outside a host.
    void startAnimating();
    void stopAnimating();
    bool isAnimating() const;

    // `seconds` since the host's clock last ticked, zero on its first frame.
    // Return whether to keep going.
    virtual bool advanceAnimation(double);

    // Off by default.
    void setWantsKeyboardFocus(bool shouldWantFocus);
    bool getWantsKeyboardFocus() const;

    // True brings up an on-screen keyboard on focus.
    virtual bool wantsTextInput() const;

    // Also gives the host's view the keyboard. Does nothing unless
    // setWantsKeyboardFocus(true).
    void grabKeyboardFocus();

    // With nothing focused, keys go to the root.
    void giveAwayKeyboardFocus();

    bool hasKeyboardFocus() const;

    virtual void focusGained();
    virtual void focusLost();

    // True consumes it; otherwise it goes to the parent. Return false for keys
    // you ignore, or Tab and window shortcuts stop here.
    virtual bool keyDown(const KeyEvent&);
    virtual bool keyUp(const KeyEvent&);

    // The deepest visible, intercepting component, topmost first; or null.
    Component* getComponentAt(Point localPoint);

    Point localPointToRoot(Point localPoint) const;
    Point rootPointToLocal(Point rootPoint) const;

    // Null while not in a host, as during construction.
    ComponentHost* getHost() const;

    // In points, outside paint(). Zero while not in a host.
    float measureText(std::string_view text, const Font& font) const;

    // In points. All zero while not in a host.
    FontMetrics getFontMetrics(const Font& font) const;

    // Zero-initialized while not in a host.
    Font getHostFont() const;

    // defaultTheme() while not in a host. Read it in paint(); don't keep it.
    const Theme& getHostTheme() const;

    bool isMouseOver() const;

    // Where Tab goes, in the order children were added, wrapping; or null.
    Component* nextComponentWantingFocus(bool forwards = true);

    // Including this one.
    int countComponentsInTree() const;

    // A PathShape member registers itself here.
    const Vector<PathShape*>& getPathShapes() const;

    // A DragAndDropTarget member registers itself here; null without one.
    DragAndDropTarget* getDropTarget() const;

    // Including this one; null without a DragAndDropContainer.
    DragAndDropContainer* findDragContainer() const;

    // Rendered in registration order: construct a layer after any it holds.
    const Vector<Layer*>& getLayers() const;

    // In construction order.
    const Vector<Gesture*>& getGestures() const;

private:
    template <typename>
    friend class SafePointer;

    friend class ComponentHost;
    friend class CanvasPainter;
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

    void unlinkChild(Component& child, bool leavesHost);

    std::weak_ptr<bool> getLifetimeToken() const;
    mutable std::shared_ptr<bool> lifetimeToken;

    void invalidateHost();
    void markCapturingLayersStale();

    void markAncestorsDirty();

    void canvasOutdated();
    bool isCanvasOutdated() const;

    bool needsRecording() const;

    Rect bounds;

    DrawList paintList;
    DrawList overList;

    // Either bit set implies descendantDirty on every ancestor. An outdated
    // canvas implies descendantDirty on the component itself as well.
    bool selfDirty = true;
    bool descendantDirty = true;

    Vector<Component*> children;
    Vector<PathShape*> pathShapes;
    Vector<Layer*> layers;
    Vector<Gesture*> gestures;
    Component* parent = nullptr;

    DragAndDropTarget* dropTarget = nullptr;
    DragAndDropContainer* dragContainer = nullptr;

    Layer* capturingLayer = nullptr;

    OwningPointer<CanvasPainter> canvasPainter;

    // Set on a root only.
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
