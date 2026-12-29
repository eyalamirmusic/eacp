#include "Component.h"

#include "../DragAndDrop/DragAndDrop.h"
#include "../Graphics/CanvasPainter.h"
#include "../Host/ComponentHost.h"
#include "../Render/Layer.h"

#include <ranges>

namespace eacp::UI
{
Component::Component() = default;

Component::~Component()
{
    canvasPainter.reset();
    lifetimeToken.reset();

    if (capturingLayer != nullptr)
        capturingLayer->setContent(nullptr);

    if (auto* found = findHost())
        found->componentDeleted(*this);

    if (auto* container = findDragContainer())
        container->componentDeleted(*this);

    for (auto* child: children)
        child->parent = nullptr;

    if (parent != nullptr)
        parent->removeChildComponent(*this);
}

void Component::setBounds(const Rect& newBounds)
{
    auto sizeChanged = newBounds.w != bounds.w || newBounds.h != bounds.h;

    bounds = newBounds;

    if (sizeChanged)
    {
        resized();
        repaint();
        return;
    }

    invalidateHost();
}

void Component::setPos(const Rect& ratio)
{
    if (parent != nullptr)
        setBounds(parent->getLocalBounds().getRelative(ratio));
}

void Component::addChildComponent(Component& child)
{
    if (child.parent == this)
        return;

    if (auto* previous = child.parent)
        previous->unlinkChild(child, previous->findHost() != findHost());

    child.parent = this;
    children.add(&child);

    if (child.needsRecording())
        child.markAncestorsDirty();

    if (auto* found = findHost())
        found->subtreeAttached(child);

    invalidateHost();
}

void Component::addAndMakeVisible(Component& child)
{
    addChildComponent(child);
    child.setVisible(true);
}

void Component::addChildren(Children childrenToAdd)
{
    for (auto& child: childrenToAdd)
        addAndMakeVisible(child);
}

void Component::removeChildComponent(Component& child)
{
    if (child.parent == this)
        unlinkChild(child, true);
}

void Component::unlinkChild(Component& child, bool leavesHost)
{
    if (auto* found = findHost())
    {
        if (leavesHost)
            found->subtreeDetached(child);
        else
            found->forgetAnimationsIn(child);
    }

    if (child.capturingLayer != nullptr)
        child.capturingLayer->setContent(nullptr);

    child.parent = nullptr;
    children.removeAllMatches(&child);

    invalidateHost();
}

void Component::addPathShape(PathShape& shape)
{
    pathShapes.add(&shape);
}

void Component::removePathShape(PathShape& shape)
{
    pathShapes.removeAllMatches(&shape);
}

void Component::addLayer(Layer& layer)
{
    layers.add(&layer);
}

void Component::removeLayer(Layer& layer)
{
    layers.removeAllMatches(&layer);
}

void Component::addGesture(Gesture& gesture)
{
    gestures.add(&gesture);

    if (auto* found = findHost())
        found->gestureAdded();
}

void Component::removeGesture(Gesture& gesture)
{
    gestures.removeAllMatches(&gesture);

    if (auto* found = findHost())
        found->gestureRemoved(gesture);
}

const Vector<Gesture*>& Component::getGestures() const
{
    return gestures;
}

void Component::setVisible(bool shouldBeVisible)
{
    if (visible == shouldBeVisible)
        return;

    visible = shouldBeVisible;

    invalidateHost();

    if (visible && needsRecording())
        markAncestorsDirty();
}

void Component::toFront()
{
    if (parent == nullptr)
        return;

    parent->children.removeAllMatches(this);
    parent->children.add(this);

    invalidateHost();
}

void Component::toBack()
{
    if (parent == nullptr)
        return;

    parent->children.removeAllMatches(this);
    parent->children.insert(0, this);

    invalidateHost();
}

void Component::setInterceptsMouseClicks(bool shouldIntercept)
{
    interceptsMouseClicks = shouldIntercept;
}

void Component::setMouseCursor(const eacp::Graphics::MouseCursor& cursorToUse)
{
    if (cursor == cursorToUse)
        return;

    cursor = cursorToUse;

    if (mouseOver)
        if (auto* owner = getHost())
            owner->updateMouseCursor();
}

void Component::setWantsKeyboardFocus(bool shouldWantFocus)
{
    wantsKeyboardFocus = shouldWantFocus;

    if (!wantsKeyboardFocus && hasKeyboardFocus())
        giveAwayKeyboardFocus();
}

void Component::grabKeyboardFocus()
{
    if (!wantsKeyboardFocus)
        return;

    if (auto* found = findHost())
        found->setFocusedComponent(this);
}

void Component::giveAwayKeyboardFocus()
{
    if (!hasKeyboardFocus())
        return;

    if (auto* found = findHost())
        found->setFocusedComponent(nullptr);
}

bool Component::hasKeyboardFocus() const
{
    auto* found = findHost();

    return found != nullptr && found->getFocusedComponent() == this;
}

namespace
{
void gatherFocusOrder(Component& component, Vector<Component*>& into)
{
    if (!component.isVisible())
        return;

    if (component.getWantsKeyboardFocus())
        into.add(&component);

    for (auto* child: component.getChildren())
        gatherFocusOrder(*child, into);
}
} // namespace

Component* Component::nextComponentWantingFocus(bool forwards)
{
    auto* root = this;

    while (root->parent != nullptr)
        root = root->parent;

    auto order = Vector<Component*> {};
    gatherFocusOrder(*root, order);

    if (order.size() == 0)
        return nullptr;

    auto index = -1;

    for (auto i = 0; i < order.size(); ++i)
        if (order[i] == this)
            index = i;

    if (index < 0)
        return forwards ? order[0] : order[order.size() - 1];

    auto next = forwards ? index + 1 : index - 1;

    if (next >= order.size())
        next = 0;
    else if (next < 0)
        next = order.size() - 1;

    return order[next];
}

DragAndDropContainer* Component::findDragContainer() const
{
    for (const auto* current = this; current != nullptr; current = current->parent)
        if (current->dragContainer != nullptr)
            return current->dragContainer;

    return nullptr;
}

ComponentHost* Component::findHost() const
{
    auto* current = this;

    while (current->parent != nullptr)
        current = current->parent;

    return current->host;
}

void Component::startAnimating()
{
    if (auto* found = findHost())
        found->startAnimating(*this);
}

void Component::stopAnimating()
{
    if (auto* found = findHost())
        found->stopAnimating(*this);
}

bool Component::isAnimating() const
{
    auto* found = findHost();

    return found != nullptr && found->isAnimating(*this);
}

void Component::repaint()
{
    if (!selfDirty)
    {
        selfDirty = true;
        markAncestorsDirty();
    }

    invalidateHost();
}

void Component::markAncestorsDirty()
{
    for (auto* current = parent; current != nullptr && !current->descendantDirty;
         current = current->parent)
        current->descendantDirty = true;
}

void Component::canvasOutdated()
{
    descendantDirty = true;
    markAncestorsDirty();

    auto* found = findHost();

    if (found != nullptr && !found->renderingLayers)
        invalidateHost();
}

bool Component::isCanvasOutdated() const
{
    return canvasPainter != nullptr && canvasPainter->isOutdated();
}

void Component::invalidateHost()
{
    markCapturingLayersStale();

    if (auto* found = findHost())
        found->repaint();
}

void Component::markCapturingLayersStale()
{
    for (auto* current = this; current != nullptr; current = current->parent)
        if (current->capturingLayer != nullptr)
            current->capturingLayer->contentChanged();
}

float Component::measureText(std::string_view text, const Font& font) const
{
    auto* found = findHost();

    return found != nullptr ? found->measureText(text, font) : 0.f;
}

FontMetrics Component::getFontMetrics(const Font& font) const
{
    auto* found = findHost();

    return found != nullptr ? found->getFontMetrics(font) : FontMetrics {};
}

Font Component::getHostFont() const
{
    auto* found = findHost();

    return found != nullptr ? found->getFont() : Font {};
}

const Theme& Component::getHostTheme() const
{
    auto* found = findHost();

    return found != nullptr ? found->getTheme() : defaultTheme();
}

bool Component::hitTest(Point localPoint) const
{
    return getLocalBounds().contains(localPoint);
}

Component* Component::getComponentAt(Point localPoint)
{
    if (!visible || !hitTest(localPoint))
        return nullptr;

    for (auto* child: std::ranges::reverse_view(children))
    {
        auto childBounds = child->getBounds();
        auto childPoint =
            Point {localPoint.x - childBounds.x, localPoint.y - childBounds.y};

        if (auto* hit = child->getComponentAt(childPoint))
            return hit;
    }

    return interceptsMouseClicks ? this : nullptr;
}

Point Component::localPointToRoot(Point localPoint) const
{
    auto result = localPoint;
    auto* current = this;

    while (current->parent != nullptr)
    {
        result.x += current->bounds.x;
        result.y += current->bounds.y;
        current = current->parent;
    }

    return result;
}

Point Component::rootPointToLocal(Point rootPoint) const
{
    auto offset = localPointToRoot({});
    return {rootPoint.x - offset.x, rootPoint.y - offset.y};
}

int Component::countComponentsInTree() const
{
    auto total = 1;

    for (const auto* child: children)
        total += child->countComponentsInTree();

    return total;
}

const Rect& Component::getBounds() const
{
    return bounds;
}

Rect Component::getLocalBounds() const
{
    return {0.f, 0.f, bounds.w, bounds.h};
}

float Component::getWidth() const
{
    return bounds.w;
}

float Component::getHeight() const
{
    return bounds.h;
}

const Vector<Component*>& Component::getChildren() const
{
    return children;
}

Component* Component::getParentComponent() const
{
    return parent;
}

bool Component::isVisible() const
{
    return visible;
}

bool Component::isShowing() const
{
    auto* current = this;

    for (; current->parent != nullptr; current = current->parent)
        if (!current->visible)
            return false;

    return current->visible && current->host != nullptr;
}

bool Component::getInterceptsMouseClicks() const
{
    return interceptsMouseClicks;
}

void Component::setPaintingIsUnclipped(bool shouldBeUnclipped)
{
    if (paintingIsUnclipped == shouldBeUnclipped)
        return;

    paintingIsUnclipped = shouldBeUnclipped;
    repaint();
}

bool Component::isPaintingUnclipped() const
{
    return paintingIsUnclipped;
}

void Component::setPaintedOnCanvas(bool shouldUseCanvas)
{
    if (isPaintedOnCanvas() == shouldUseCanvas)
        return;

    if (shouldUseCanvas)
        canvasPainter.create(*this);
    else
        canvasPainter.reset();

    repaint();
}

bool Component::isPaintedOnCanvas() const
{
    return canvasPainter != nullptr;
}

const eacp::Graphics::MouseCursor& Component::getMouseCursor() const
{
    return cursor;
}

bool Component::needsRepaint() const
{
    return selfDirty || isCanvasOutdated();
}

void Component::paint(Graphics&) {}

void Component::paintOverChildren(Graphics&) {}

void Component::resized() {}

void Component::mouseEnter(const MouseEvent&) {}

void Component::mouseExit(const MouseEvent&) {}

void Component::mouseDown(const MouseEvent&) {}

void Component::mouseDrag(const MouseEvent&) {}

void Component::mouseUp(const MouseEvent&) {}

void Component::mouseMove(const MouseEvent&) {}

void Component::mouseDoubleClick(const MouseEvent&) {}

std::weak_ptr<bool> Component::getLifetimeToken() const
{
    if (lifetimeToken == nullptr)
        lifetimeToken = std::make_shared<bool>(true);

    return lifetimeToken;
}

bool Component::mouseWheelMove(const MouseEvent&)
{
    return false;
}

bool Component::mouseMagnify(const MouseEvent&)
{
    return false;
}

bool Component::interceptsTouch(const MouseEvent&)
{
    return false;
}

bool Component::claimsTouchDrag(const MouseEvent&)
{
    return false;
}

void Component::mouseCancel(const MouseEvent&) {}

bool Component::advanceAnimation(double)
{
    return false;
}

bool Component::getWantsKeyboardFocus() const
{
    return wantsKeyboardFocus;
}

bool Component::wantsTextInput() const
{
    return false;
}

void Component::focusGained() {}

void Component::focusLost() {}

bool Component::keyDown(const KeyEvent&)
{
    return false;
}

bool Component::keyUp(const KeyEvent&)
{
    return false;
}

ComponentHost* Component::getHost() const
{
    return findHost();
}

bool Component::startFileDrag(const Vector<std::string>& paths,
                              const eacp::Graphics::FileDragOptions& options)
{
    if (auto* owner = getHost())
        return owner->startFileDrag(paths, options);

    return false;
}

bool Component::isMouseOver() const
{
    return mouseOver;
}

const Vector<PathShape*>& Component::getPathShapes() const
{
    return pathShapes;
}

DragAndDropTarget* Component::getDropTarget() const
{
    return dropTarget;
}

const Vector<Layer*>& Component::getLayers() const
{
    return layers;
}

void Component::setDropTarget(DragAndDropTarget* target)
{
    dropTarget = target;
}

void Component::setDragContainer(DragAndDropContainer* container)
{
    dragContainer = container;
}

bool Component::needsRecording() const
{
    return selfDirty || descendantDirty;
}
} // namespace eacp::UI
