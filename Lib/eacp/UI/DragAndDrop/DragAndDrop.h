#pragma once

#include "../Component/Component.h"

#include <string>

namespace eacp::UI
{
struct DragInfo
{
    std::string type;

    int itemId = 0;

    // Null once that component has gone, the normal end of a drag that moves it.
    Component* source = nullptr;

    // In the coordinates of the component being told.
    Point position;
};

// Held as a member of its component; see the README's "Drag and drop".
class DragAndDropTarget
{
public:
    explicit DragAndDropTarget(Component& ownerToUse);
    ~DragAndDropTarget();

    DragAndDropTarget(const DragAndDropTarget&) = delete;
    DragAndDropTarget& operator=(const DragAndDropTarget&) = delete;

    // Returning false passes the drag on to the next target up the tree.
    std::function<bool(const DragInfo&)> isInterestedIn = [](const DragInfo&)
    { return true; };

    // Enter and exit are matched: a drop over a target exits it first.
    std::function<void(const DragInfo&)> itemDragEnter = [](const DragInfo&) {};
    std::function<void(const DragInfo&)> itemDragMove = [](const DragInfo&) {};
    std::function<void(const DragInfo&)> itemDragExit = [](const DragInfo&) {};

    std::function<void(const DragInfo&)> itemDropped = [](const DragInfo&) {};

    Component& getComponent() const;

private:
    Component& owner;
};

// One per subtree that drags things about, held by the ancestor of every source
// and target.
class DragAndDropContainer
{
public:
    explicit DragAndDropContainer(Component& ownerToUse);
    ~DragAndDropContainer();

    DragAndDropContainer(const DragAndDropContainer&) = delete;
    DragAndDropContainer& operator=(const DragAndDropContainer&) = delete;

    // `paintImage` draws what follows the pointer, centred on it. Starting a
    // drag while another runs ends the first without a drop.
    void startDragging(DragInfo info,
                       Component& source,
                       Point imageSize,
                       std::function<void(Graphics&, const Rect&)> paintImage);

    // In root coordinates, as Component::localPointToRoot gives.
    void dragTo(Point positionInRoot);
    void drop(Point positionInRoot);

    void cancelDrag();

    bool isDragging() const;
    const DragInfo& getCurrentDrag() const;

private:
    friend class Component;

    struct DragImage final : Component
    {
        DragImage();

        void paint(Graphics& g) override;

        std::function<void(Graphics&, const Rect&)> painter = [](Graphics&,
                                                                 const Rect&) {};
    };

    void componentDeleted(Component& component);

    DragAndDropTarget* findTargetAt(Point positionInRoot) const;
    DragAndDropTarget* findTargetIn(Component& component, Point localPoint) const;
    void setTarget(DragAndDropTarget* target, Point positionInRoot);
    void moveImageTo(Point positionInRoot);
    void finishDrag();

    Component& owner;
    DragImage image;

    DragInfo current;
    DragAndDropTarget* currentTarget = nullptr;

    Point imageSize {160.f, 48.f};
    bool dragging = false;
};
} // namespace eacp::UI
