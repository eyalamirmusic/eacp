#include "View.h"
#include "../Image/Image.h"
#include "../Window/Window.h"
#include <eacp/Core/Platform/Platform.h>
#include <algorithm>
#include <ranges>
#include <utility>

namespace eacp::Graphics
{
namespace
{
// Whether `view` is `ancestor` or sits somewhere below it. Null is in nothing.
bool isWithin(const View* view, const View& ancestor)
{
    for (; view != nullptr; view = view->getParent())
        if (view == &ancestor)
            return true;

    return false;
}
} // namespace

bool isPopupMenuClick(MouseButton button, const ModifierKeys& modifiers)
{
    if (button == MouseButton::Right)
        return true;

    return Platform::isMac() && button == MouseButton::Left && modifiers.control;
}

Image View::renderNativeContent(float)
{
    return {};
}

bool View::renderNativeContentToTarget(void*, float)
{
    return false;
}

void View::captureAsyncContent(float, std::function<void(Image)> done)
{
    done({});
}

View& View::setHandlesMouseEvents(bool value)
{
    properties.handlesMouseEvents = value;
    return *this;
}

View& View::setHandlesTouchEvents(bool value)
{
    properties.handlesTouchEvents = value;
    return *this;
}

View& View::setGrabsFocusOnMouseDown(bool value)
{
    properties.grabsFocusOnMouseDown = value;
    return *this;
}

View& View::setIgnoresMouseEvents(bool value)
{
    properties.ignoresMouseEvents = value;
    return *this;
}

View& View::setWantsTextInput(bool value)
{
    if (properties.wantsTextInput == value)
        return *this;

    properties.wantsTextInput = value;

    if (hasFocus())
        focus();

    return *this;
}

void* View::nativeFocusTarget()
{
    return getHandle();
}

void View::removeFromParent()
{
    if (parent != nullptr)
        parent->removeSubview(*this);

    parent = nullptr;
}

// Nothing owns a view's subviews, so a parent can die first: that is just the
// order its owner's members are destroyed in. The subviews must not keep
// pointing at it, or the next thing they do through their parent, their own
// destruction included, reads freed memory.
//
// Called after removeFromParent(), never before. The ancestors clear what they
// hold inside the removed subtree - hover, press, key focus, touches - by
// walking up from those views through their parents, so the subtree has to be
// intact while that happens.
//
// Walks a list moved out first: a platform callback during the native detach
// (AppKit's, inside removeFromSuperview) could add or remove subviews.
void View::detachSubviews()
{
    auto orphans = std::exchange(subviews, {});

    for (auto* view: orphans)
    {
        viewRemoved(*view);
        view->parent = nullptr;
    }
}

Window* View::getWindow() const
{
    // Only the view a window adopted carries the pointer, so a subview walks up
    // to find it. Reading it off the root rather than caching it per view is
    // what makes a subtree moved from one window to another need no bookkeeping:
    // the answer follows the parent chain it already moved along.
    const View* root = this;

    while (root->parent != nullptr)
        root = root->parent;

    return root->ownerWindow;
}

void View::resized() {}

void View::paint(Context&) {}

bool View::hasAsyncContent() const
{
    return false;
}

void View::mouseDown(const MouseEvent&) {}
void View::mouseUp(const MouseEvent&) {}
void View::mouseDragged(const MouseEvent&) {}
void View::mouseMoved(const MouseEvent&) {}
void View::mouseEntered(const MouseEvent&) {}
void View::mouseExited(const MouseEvent&) {}
void View::mouseWheel(const MouseEvent&) {}
void View::mouseMagnify(const MouseEvent&) {}

bool View::fileDragEnter(const Vector<std::string>&, Point)
{
    return false;
}

bool View::fileDragMove(const Vector<std::string>&, Point)
{
    return false;
}

void View::fileDragExit() {}
void View::filesDropped(const Vector<std::string>&, Point) {}

void View::touchBegan(const TouchEvent&) {}
void View::touchMoved(const TouchEvent&) {}
void View::touchEnded(const TouchEvent&) {}

void View::resizeStarted() {}
void View::resizeFinished() {}
void View::backingScaleChanged() {}
void View::hostWindowMoved() {}
void View::hostWindowVisibilityChanged(bool) {}
void View::visibilityChanged(bool) {}
void View::safeAreaInsetsChanged() {}

void View::notifyVisibilityChanged(bool effectivelyVisible)
{
    visibilityChanged(effectivelyVisible);

    for (auto* child: subviews)
        if (child->visible)
            child->notifyVisibilityChanged(effectivelyVisible);
}

Rect View::getLocalBounds() const
{
    auto b = getBounds();
    b.x = 0.f;
    b.y = 0.f;

    return b;
}

void View::addChildren(ChildViews views)
{
    for (auto& view: views)
        addSubview(view);
}

void View::addSubview(View& view)
{
    if (subviews.contains(&view))
        return;

    view.removeFromParent();
    view.parent = this;
    subviews.add(&view);

    // Key focus is the window's, and a subtree joining another tree is no
    // longer the root of anything: whatever it had focused is dropped rather
    // than carried up, as AppKit ignores makeFirstResponder for a view that is
    // in no window. Left in place it would also misroute dispatchKeyEvent
    // called on the subtree's former root.
    view.keyFocus = nullptr;

    viewAdded(view);
}

void View::removeSubview(View& view)
{
    if (subviews.removeAllMatches(&view) > 0)
    {
        clearMouseTargetsIn(view);
        forgetTouchesIn(view);
        forgetKeyFocusIn(view);
        viewRemoved(view);

        // Last, since the clearing above walks up through the removed views.
        // Left set, the parent pointer outlives the removal and dangles once
        // this view is destroyed.
        if (view.parent == this)
            view.parent = nullptr;
    }
}

// hoveredView/mouseDownTarget are recorded on whichever view the platform
// event arrived at -- usually the window root -- and can point anywhere below
// it. Clearing them on the whole ancestor chain keeps them from dangling when
// the removed subtree is destroyed.
void View::clearMouseTargetsIn(View& view)
{
    for (auto* ancestor = this; ancestor != nullptr; ancestor = ancestor->parent)
    {
        if (isWithin(ancestor->hoveredView, view))
            ancestor->hoveredView = nullptr;

        if (isWithin(ancestor->mouseDownTarget, view))
            ancestor->mouseDownTarget = nullptr;
    }
}

Rect View::getRelativeBounds(const Rect& ratio) const
{
    return getLocalBounds().getRelative(ratio);
}

void View::setBoundsRelative(const Rect& ratio)
{
    if (parent != nullptr)
    {
        setBounds(parent->getRelativeBounds(ratio));
    }
}

void View::scaleToFit()
{
    setBoundsRelative({0.f, 0.f, 1.f, 1.f});
}

void View::scaleToFit(ChildViews views)
{
    for (auto& view: views)
        view.get().scaleToFit();
}

View* View::hitTest(const Point& point)
{
    if (properties.ignoresMouseEvents || !getLocalBounds().contains(point))
        return nullptr;

    for (auto child: std::ranges::reverse_view(subviews))
    {
        auto childBounds = child->getBounds();
        auto childPoint = Point {point.x - childBounds.x, point.y - childBounds.y};

        if (auto* hit = child->hitTest(childPoint))
            return hit;
    }

    if (properties.handlesMouseEvents)
        return this;

    return nullptr;
}

Point View::convertPointToDescendant(const Point& point, View* descendant)
{
    if (descendant == nullptr || descendant == this)
        return point;

    auto offset = Point(0.f, 0.f);

    auto current = descendant;

    while (current != nullptr && current != this)
    {
        auto bounds = current->getBounds();
        offset.x += bounds.x;
        offset.y += bounds.y;
        current = current->parent;
    }

    return {point.x - offset.x, point.y - offset.y};
}

MouseEvent View::createLocalEvent(const MouseEvent& event,
                                  View* target,
                                  MouseEventType type)
{
    MouseEvent localEvent = event;
    localEvent.pos = convertPointToDescendant(event.pos, target);
    localEvent.downPos = convertPointToDescendant(event.downPos, target);
    localEvent.type = type;
    return localEvent;
}

void View::forwardDragOrUpToCapturedTarget(const MouseEvent& event)
{
    if (mouseDownTarget != nullptr)
    {
        mouseDownTarget->handleMouseEvent(
            createLocalEvent(event, mouseDownTarget, event.type));
    }

    if (event.type == MouseEventType::Up)
        mouseDownTarget = nullptr;
}

void View::updateHoverTracking(View* target, const MouseEvent& event)
{
    if (target == hoveredView)
        return;

    if (hoveredView != nullptr)
    {
        hoveredView->handleMouseEvent(
            createLocalEvent(event, hoveredView, MouseEventType::Exited));
    }

    if (target != nullptr)
    {
        target->handleMouseEvent(
            createLocalEvent(event, target, MouseEventType::Entered));
    }

    hoveredView = target;
}

void View::dispatchHoverEvent(View* target, const MouseEvent& event)
{
    updateHoverTracking(target, event);

    if (target != nullptr && event.type == MouseEventType::Moved)
    {
        target->handleMouseEvent(
            createLocalEvent(event, target, MouseEventType::Moved));
    }
}

void View::dispatchExitEvent(const MouseEvent& event)
{
    if (hoveredView == nullptr)
        return;

    hoveredView->handleMouseEvent(
        createLocalEvent(event, hoveredView, MouseEventType::Exited));
    hoveredView = nullptr;
}

void View::dispatchMouseDown(View* target, const MouseEvent& event)
{
    mouseDownTarget = target;

    if (target != nullptr)
        target->handleMouseEvent(createLocalEvent(event, target, event.type));
}

bool View::dispatchKeyEvent(const KeyEvent& event)
{
    if (auto* window = getWindow())
        window->events.input.keyEvent(event);

    // The parent is read before the view is asked, because a handler may well
    // tear its own view down (a popup dismissed by the key that closes it), and
    // a view gone that way has kept the key or has nowhere left to pass it.
    auto* view = keyFocus != nullptr ? keyFocus : this;

    while (view != nullptr)
    {
        auto* next = view->parent;

        if (view->handleKeyEvent(event))
            return true;

        view = next;
    }

    return false;
}

bool View::handleKeyEvent(const KeyEvent& event)
{
    keyKept = true;

    if (event.type == KeyEventType::Down)
        keyDown(event);
    else
        keyUp(event);

    return keyKept;
}

View* View::getRoot()
{
    auto* root = this;

    while (root->parent != nullptr)
        root = root->parent;

    return root;
}

const View* View::getRoot() const
{
    return const_cast<View*>(this)->getRoot();
}

// One record per tree rather than a flag per view, so that focusing one view is
// by construction unfocusing the last, as making a view first responder resigns
// the one before it.
void View::takeKeyFocus()
{
    getRoot()->keyFocus = this;
}

bool View::holdsKeyFocus() const
{
    return getRoot()->keyFocus == this;
}

void View::forgetKeyFocusIn(View& removed)
{
    auto* root = getRoot();

    if (isWithin(root->keyFocus, removed))
        root->keyFocus = nullptr;
}

void View::passKeyOn()
{
    keyKept = false;
}

void View::keyDown(const KeyEvent&)
{
    passKeyOn();
}

void View::keyUp(const KeyEvent&)
{
    passKeyOn();
}

void View::dispatchMouseEvent(const MouseEvent& event)
{
    if (ownerWindow != nullptr)
        ownerWindow->events.input.mouseEvent(event);

    if (event.type == MouseEventType::Dragged || event.type == MouseEventType::Up)
    {
        forwardDragOrUpToCapturedTarget(event);
        return;
    }

    auto* target = hitTest(event.pos);

    if (event.type == MouseEventType::Moved || event.type == MouseEventType::Entered)
    {
        dispatchHoverEvent(target, event);
        return;
    }

    if (event.type == MouseEventType::Exited)
    {
        dispatchExitEvent(event);
        return;
    }

    if (event.type == MouseEventType::Down)
    {
        dispatchMouseDown(target, event);
        return;
    }

    if (target != nullptr)
        target->handleMouseEvent(createLocalEvent(event, target, event.type));
}

void View::handleMouseEvent(const MouseEvent& event)
{
    switch (event.type)
    {
        case MouseEventType::Down:
            if (properties.grabsFocusOnMouseDown)
                focus();
            mouseDown(event);
            break;
        case MouseEventType::Up:
            mouseUp(event);
            break;
        case MouseEventType::Dragged:
            mouseDragged(event);
            break;
        case MouseEventType::Moved:
            mouseMoved(event);
            break;
        case MouseEventType::Entered:
            mouseEntered(event);
            break;
        case MouseEventType::Exited:
            mouseExited(event);
            break;
        case MouseEventType::Wheel:
            mouseWheel(event);
            break;
        case MouseEventType::Magnify:
            mouseMagnify(event);
            break;
    }
}

View* View::touchTarget(const Point& point)
{
    if (!getLocalBounds().contains(point))
        return nullptr;

    for (auto child: std::ranges::reverse_view(subviews))
    {
        auto childBounds = child->getBounds();
        auto childPoint = Point {point.x - childBounds.x, point.y - childBounds.y};

        if (auto* hit = child->touchTarget(childPoint))
            return hit;
    }

    if (properties.handlesTouchEvents || properties.handlesMouseEvents)
        return this;

    return nullptr;
}

void View::dispatchTouchEvent(const TouchEvent& event)
{
    if (event.phase == TouchPhase::Began)
    {
        beginTouch(event);
        return;
    }

    auto* touch =
        touches.findIf([&](const ActiveTouch& t) { return t.id == event.id; });

    if (touch == nullptr)
        return;

    auto withDown = event;
    withDown.downPos = touch->downPos;

    auto previousPos = touch->lastPos;
    touch->lastPos = event.pos;

    if (touch->view != nullptr)
        sendTouch(*touch->view, withDown);
    else
        sendTouchAsMouse(withDown, previousPos);

    if (event.phase == TouchPhase::Ended || event.phase == TouchPhase::Cancelled)
        touches.removeIndexesMatching([&](const ActiveTouch& t)
                                      { return t.id == event.id; });
}

void View::beginTouch(const TouchEvent& event)
{
    touches.removeIndexesMatching([&](const ActiveTouch& t)
                                  { return t.id == event.id; });

    auto withDown = event;
    withDown.downPos = event.pos;

    auto* target = touchTarget(event.pos);

    if (target != nullptr && target->properties.handlesTouchEvents)
    {
        touches.add({event.id, target, event.pos, event.pos});
        sendTouch(*target, withDown);
        return;
    }

    auto mouseIsTaken =
        touches.findIf([](const ActiveTouch& t) { return t.view == nullptr; })
        != nullptr;

    if (mouseIsTaken)
        return;

    touches.add({event.id, nullptr, event.pos, event.pos});
    sendTouchAsMouse(withDown, event.pos);
}

void View::sendTouch(View& target, const TouchEvent& event)
{
    auto local = event;
    local.pos = convertPointToDescendant(event.pos, &target);
    local.downPos = convertPointToDescendant(event.downPos, &target);

    switch (event.phase)
    {
        case TouchPhase::Began:
            target.touchBegan(local);
            break;
        case TouchPhase::Moved:
            target.touchMoved(local);
            break;
        case TouchPhase::Ended:
        case TouchPhase::Cancelled:
            target.touchEnded(local);
            break;
    }
}

void View::sendTouchAsMouse(const TouchEvent& event, Point previousPos)
{
    auto mouse = MouseEvent {};
    mouse.pos = event.pos;
    mouse.downPos = event.downPos;
    mouse.delta = {event.pos.x - previousPos.x, event.pos.y - previousPos.y};
    mouse.button = MouseButton::Left;
    mouse.timestamp = event.timestamp;
    mouse.fromTouch = true;

    switch (event.phase)
    {
        case TouchPhase::Began:
            mouse.type = MouseEventType::Down;
            break;
        case TouchPhase::Moved:
            mouse.type = MouseEventType::Dragged;
            break;
        case TouchPhase::Ended:
        case TouchPhase::Cancelled:
            mouse.type = MouseEventType::Up;
            break;
    }

    if (mouse.type != MouseEventType::Dragged)
    {
        mouse.pressure = event.pressure;
        mouse.clickCount = event.tapCount;
    }

    dispatchMouseEvent(mouse);
}

void View::forgetTouchesIn(View& removed)
{
    getRoot()->touches.removeIndexesMatching([&](const ActiveTouch& t)
                                             { return isWithin(t.view, removed); });
}

Insets View::getSafeAreaInsets() const
{
    if (parent == nullptr)
        return safeAreaInsets;

    auto outer = parent->getSafeAreaInsets();
    auto bounds = getBounds();
    auto parentBounds = parent->getLocalBounds();

    return {.top = std::max(0.f, outer.top - bounds.y),
            .left = std::max(0.f, outer.left - bounds.x),
            .bottom =
                std::max(0.f, outer.bottom - (parentBounds.h - bounds.bottom())),
            .right = std::max(0.f, outer.right - (parentBounds.w - bounds.right()))};
}

void View::setSafeAreaInsets(const Insets& insets)
{
    if (insets.top == safeAreaInsets.top && insets.left == safeAreaInsets.left
        && insets.bottom == safeAreaInsets.bottom
        && insets.right == safeAreaInsets.right)
        return;

    safeAreaInsets = insets;
    notifySafeAreaInsetsChanged();
}

void View::notifySafeAreaInsetsChanged()
{
    safeAreaInsetsChanged();

    for (auto* child: subviews)
        child->notifySafeAreaInsetsChanged();
}

bool View::isHovering() const
{
    return getLocalBounds().contains(getMousePosition());
}

void View::addLayer(Layer& layer)
{
    if (layers.contains(&layer))
        return;

    layers.add(&layer);
    layer.attachTo(*this);
}

void View::removeLayer(Layer& layer)
{
    if (layers.removeAllMatches(&layer) > 0)
        layer.detachFromView();
}
} // namespace eacp::Graphics
