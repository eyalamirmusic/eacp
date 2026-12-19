#pragma once

#include "Widgets.h"

#include <functional>

namespace eacp::UI
{
struct ScrollbarStyle
{
    Color track = defaultTheme().get(ThemeKeys::outline);
    Color thumb = defaultTheme().get(ThemeKeys::dimText);

    float thickness = 8.f;
    float minimumThumbLength = 24.f;
};

// Scrolls whichever axes its content overflows; unlike ScrollPanel it never
// resizes the content. The view position is the content point at the top-left.
class Viewport : public Component
{
public:
    Viewport();

    // Not owned and not resized. Replacing it scrolls back to the top-left.
    void setContent(Component& newContent);
    Component* getContent() const;

    // Keeps the view position as far as the new size allows.
    void setContentSize(float width, float height);

    // Call after resizing the content another way.
    void contentResized();

    void setViewPosition(Point newPosition);
    Point getViewPosition() const;

    // Zero on an axis the content fits on.
    Point getMaximumViewPosition() const;

    // The bounds less the shown scrollbars.
    Rect getViewArea() const;

    void setScrollbarsShown(bool horizontal, bool vertical);
    bool isHorizontalScrollbarShown() const;
    bool isVerticalScrollbarShown() const;

    void setScrollbarStyle(const ScrollbarStyle& newStyle);
    const ScrollbarStyle& getScrollbarStyle() const;

    // Empty while that bar is not shown.
    Rect getHorizontalTrackBounds() const;
    Rect getVerticalTrackBounds() const;
    Rect getHorizontalThumbBounds() const;
    Rect getVerticalThumbBounds() const;

    void setDrawsBackground(bool shouldDraw);
    bool getDrawsBackground() const;

    // Points per notch of a wheel that counts in lines.
    void setWheelLineSize(float points);

    bool isFlinging() const;

    std::function<void(Point)> onViewPositionChanged = [](Point) {};

    void paint(Graphics& g) override;
    void paintOverChildren(Graphics& g) override;
    void resized() override;

    bool mouseWheelMove(const MouseEvent& event) override;

    void mouseDown(const MouseEvent& event) override;
    void mouseDrag(const MouseEvent& event) override;
    void mouseUp(const MouseEvent& event) override;
    void mouseCancel(const MouseEvent&) override;

    bool interceptsTouch(const MouseEvent& event) override;
    bool claimsTouchDrag(const MouseEvent& event) override;
    bool advanceAnimation(double seconds) override;

private:
    class ScrollbarArea final : public Component
    {
    public:
        ScrollbarArea(Viewport& ownerToUse, ScrollAxes axisToUse);

        void mouseDown(const MouseEvent& event) override;
        void mouseDrag(const MouseEvent& event) override;
        void mouseUp(const MouseEvent& event) override;
        void mouseCancel(const MouseEvent& event) override;
        bool claimsTouchDrag(const MouseEvent& event) override;

    private:
        Point origin() const;

        Viewport& owner;
        ScrollAxes axis;
    };

    struct BarsShown
    {
        bool horizontal = false;
        bool vertical = false;
    };

    BarsShown barsShown() const;
    Point contentSize() const;
    Rect trackBounds(ScrollAxes axis) const;
    Rect thumbBounds(ScrollAxes axis) const;

    void layOut();
    void placeScrollbarArea(ScrollbarArea& area, const Rect& track);
    void moveTo(Point wanted);
    void raiseScrollbarAreas();

    void pressScrollbar(ScrollAxes axis, Point position);
    void dragScrollbar(ScrollAxes axis, Point position);
    void releaseScrollbar();

    Component* content = nullptr;
    Point viewPosition;

    ScrollbarStyle style;
    bool showHorizontalBar = true;
    bool showVerticalBar = true;
    bool drawsBackground = false;
    float wheelLineSize = 40.f;

    bool draggingThumb = false;
    ScrollAxes thumbAxis = ScrollAxes::vertical;
    float thumbDragStart = 0.f;
    float viewAtThumbDragStart = 0.f;

    ScrollbarArea horizontalArea {*this, ScrollAxes::horizontal};
    ScrollbarArea verticalArea {*this, ScrollAxes::vertical};

    TouchScrolling touchScroll {*this};
};
} // namespace eacp::UI
