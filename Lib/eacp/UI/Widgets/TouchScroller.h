#pragma once

#include "../Component/MouseEvent.h"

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

// Answers offset deltas, positive toward the end of the content; the caller
// owns and clamps the offset and calls stop() at an edge. Times are in seconds,
// from the caller, never a clock.
class TouchScroller
{
public:
    explicit TouchScroller(ScrollAxes axesToUse = ScrollAxes::vertical);

    // Takes effect from the next press; a gesture keeps the axes it began with.
    void setAxes(ScrollAxes newAxes);
    ScrollAxes getAxes() const;

    static bool isScrollMovement(Point movement,
                                 ScrollAxes axes = ScrollAxes::vertical);

    // Stops a fling.
    void press(Point position, double time);

    // Zero until the movement passes the slop.
    Point drag(Point position, double time);

    // Whether it started a fling.
    bool release(Point position, double time);

    // Zero once the fling has stopped.
    Point advance(double seconds);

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

    Array<Sample, 8> samples;
    int sampleCount = 0;
    int nextSample = 0;

    ScrollAxes axes = ScrollAxes::vertical;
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

    void press(const MouseEvent& event);
    float drag(const MouseEvent& event, float offset);
    Point drag(const MouseEvent& event, Point offset);

    // Whether it was a tap: no scroll, and not a press that stopped a fling.
    bool release(const MouseEvent& event);

    void stop();

    // Clamped to 0 and `maximum`.
    float advance(double seconds, float offset, float maximum);
    Point advance(double seconds, Point offset, Point maximum);

    static bool isScrollDrag(const MouseEvent& event, float maximum);
    static bool isScrollDrag(const MouseEvent& event, Point maximum);

    // Vertical when neither axis has room.
    static ScrollAxes axesWithRoom(Point maximum);

    bool isFlinging() const;

private:
    Component& owner;
    TouchScroller scroller;
    bool pressStoppedFling = false;
};
} // namespace eacp::UI
