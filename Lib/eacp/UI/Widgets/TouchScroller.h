#pragma once

#include "../Component/MouseEvent.h"
#include "RubberBand.h"

namespace eacp::UI
{
class Component;

// Points a touch travels before a press becomes a drag.
constexpr auto touchSlop = 8.f;

bool isWithinTouchSlop(Point from, Point to);

bool isTouchTap(const MouseEvent& event);

enum class ScrollAxes
{
    vertical,
    horizontal,
    both
};

// The ends a scroll may be pulled past.
struct OverscrollEdges
{
    static OverscrollEdges along(ScrollAxes axes);

    bool left = false;
    bool top = false;
    bool right = false;
    bool bottom = false;
};

// Answers offset deltas, positive toward the end of the content; the caller
// owns and clamps the offset and calls stop() at an edge. Times are in seconds,
// from the caller, never a clock. With both axes, a drag that starts mostly
// along one keeps to it until the next press.
class TouchScroller
{
public:
    explicit TouchScroller(ScrollAxes axesToUse = ScrollAxes::vertical);

    // Takes effect from the next press; a gesture keeps the axes it began with.
    void setAxes(ScrollAxes newAxes);
    ScrollAxes getAxes() const;

    static bool isScrollMovement(Point movement,
                                 ScrollAxes axes = ScrollAxes::vertical);

    // Stops a fling as a landing finger does: a flick the same way soon after
    // adds its speed. For a caller whose press() comes later than the landing;
    // call it on every landing, with the landing's time. Ends any drag that was
    // never released.
    void catchFling(double time);

    // Catches a fling still running.
    void press(Point position, double time);

    // Zero until the movement passes the slop.
    Point drag(Point position, double time);

    // Whether it started a fling.
    bool release(Point position, double time);

    // Zero once the fling has stopped.
    Point advance(double seconds);

    void setVelocity(Point newVelocity);

    // These also drop the speed of a caught fling.
    void stop();
    void stopHorizontally();
    void stopVertically();

    bool isDragging() const;
    bool isFlinging() const;

    // Scroll offset per second, positive toward the end of the content.
    Point getVelocity() const;

private:
    struct Sample
    {
        Point position;
        double time = 0.0;
    };

    Point alongAxes(Point point) const;
    Point slopEdge(Point movement) const;
    void addSample(Point position, double time);
    Point releaseVelocity(double now) const;

    Point caughtVelocity;
    double caughtAt = 0.0;

    Array<Sample, 8> samples;
    int sampleCount = 0;
    int nextSample = 0;

    ScrollAxes axes = ScrollAxes::vertical;
    ScrollAxes gestureAxes = ScrollAxes::vertical;
    Point downPosition;
    Point lastPosition;
    Point velocity;
    bool pressed = false;
    bool dragging = false;
};

// A TouchScroller driven by a component's touch events. The owner's
// advanceAnimation forwards to advance(); the float overloads are vertical only.
class TouchScrolling
{
public:
    explicit TouchScrolling(Component& ownerToUse,
                            ScrollAxes axes = ScrollAxes::vertical);

    // Takes effect from the next press.
    void setAxes(ScrollAxes newAxes);

    // None by default. An edge turned off lets go of its overscroll at once.
    void setOverscroll(OverscrollEdges edges, Point viewportSize);

    // How far past an edge the content is, positive toward its end: show it as
    // if scrolled to the offset plus this.
    Point getOverscroll() const;

    // For an owner that calls press() only once a drag is recognised: call it as
    // every finger lands. Unlike stop(), a flick the same way soon after adds
    // the fling's speed.
    void catchFling(const MouseEvent& landing);

    // Catches a fling still running.
    void press(const MouseEvent& event);

    // Not clamped, and never overscrolls.
    float drag(const MouseEvent& event, float offset);
    Point drag(const MouseEvent& event, Point offset);

    // Clamped to 0 and `maximum`; what goes past becomes the overscroll.
    float drag(const MouseEvent& event, float offset, float maximum);
    Point drag(const MouseEvent& event, Point offset, Point maximum);

    // Whether it was a tap: no scroll, and not a press that stopped a fling.
    bool release(const MouseEvent& event);

    // For a gesture taken away: any overscroll springs back.
    void cancel();

    // Also drops the speed of a caught fling, and any overscroll at once.
    void stop();

    // Clamped to 0 and `maximum`; a fling that reaches either overscrolls.
    float advance(double seconds, float offset, float maximum);
    Point advance(double seconds, Point offset, Point maximum);

    static bool isScrollDrag(const MouseEvent& event, float maximum);
    static bool isScrollDrag(const MouseEvent& event, Point maximum);

    // Vertical when neither axis has room.
    static ScrollAxes axesWithRoom(Point maximum);

    // Including overscroll springing back.
    bool isFlinging() const;

private:
    bool isSpringingBack() const;
    void letGoOfOverscroll();

    Component& owner;
    TouchScroller scroller;
    RubberBand horizontalBand;
    RubberBand verticalBand;
    bool pressStoppedFling = false;
};
} // namespace eacp::UI
