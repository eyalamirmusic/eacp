#include "TouchScroller.h"

#include "../Component/Component.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace eacp::UI
{
namespace
{
// Seconds.
constexpr auto flingSampleWindow = 0.1;
constexpr auto longestRestKeepingCaughtFling = 0.15;
constexpr auto longestTouchKeepingCaughtFling = 0.5;

// Points per second.
constexpr auto minimumFlingVelocity = 50.f;
constexpr auto maximumFlingVelocity = 8000.f;
constexpr auto stoppingVelocity = 10.f;

// UIScrollView's normal deceleration: 0.998 of the speed kept per millisecond.
constexpr auto flingDecayPerSecond = 2.002;

constexpr auto axisLockDegrees = 25.f;

Point scaled(Point point, float factor)
{
    return {point.x * factor, point.y * factor};
}

float magnitude(Point point)
{
    return std::hypot(point.x, point.y);
}

float withCaughtSpeed(float flicked, float caught)
{
    auto isFlick = std::abs(flicked) >= minimumFlingVelocity;
    auto sameWay = flicked * caught > 0.f;

    return isFlick && sameWay ? flicked + caught : flicked;
}

ScrollAxes axesLockedBy(Point movement)
{
    auto degreesFromHorizontal =
        std::atan2(std::abs(movement.y), std::abs(movement.x)) * 180.f
        / std::numbers::pi_v<float>;

    if (degreesFromHorizontal <= axisLockDegrees)
        return ScrollAxes::horizontal;

    if (degreesFromHorizontal >= 90.f - axisLockDegrees)
        return ScrollAxes::vertical;

    return ScrollAxes::both;
}

double speedKeptAfter(double seconds)
{
    return std::exp(-flingDecayPerSecond * seconds);
}

float clampedTo(float offset, float maximum)
{
    return std::clamp(offset, 0.f, std::max(0.f, maximum));
}

// One axis of a fling over a step.
struct Coast
{
    static Coast from(float speed, double seconds)
    {
        auto kept = speedKeptAfter(seconds);
        auto distance = speed * (1.0 - kept) / flingDecayPerSecond;

        return {.speed = speed, .seconds = seconds, .distance = (float) distance};
    }

    float endSpeed() const { return speed * (float) speedKeptAfter(seconds); }

    float speed = 0.f;
    double seconds = 0.0;
    float distance = 0.f;
};

float dragAlong(RubberBand& band, float travel, float offset, float maximum)
{
    auto start = clampedTo(offset, maximum);
    auto wanted = start + band.takeBack(travel);
    auto reached = clampedTo(wanted, maximum);

    band.pull(wanted - reached);
    return reached;
}

void overshootFrom(RubberBand& band, Coast coast, float offset, float reached)
{
    auto pastEnd = offset + coast.distance - reached;

    if (pastEnd * coast.speed <= 0.f)
        return;

    auto direction = std::copysign(1.f, coast.speed);
    auto speed = std::abs((double) coast.speed);
    auto distanceToEnd = std::max(0.f, (reached - offset) * direction);
    auto speedLeft = speed - distanceToEnd * flingDecayPerSecond;

    if (speedLeft <= 0.0)
        return;

    auto secondsToEnd = std::log(speed / speedLeft) / flingDecayPerSecond;

    band.overshoot((float) speedLeft * direction);
    band.advance(coast.seconds - secondsToEnd);
}
} // namespace

OverscrollEdges OverscrollEdges::along(ScrollAxes axes)
{
    auto across = axes != ScrollAxes::vertical;
    auto upAndDown = axes != ScrollAxes::horizontal;

    return {.left = across, .top = upAndDown, .right = across, .bottom = upAndDown};
}

bool isWithinTouchSlop(Point from, Point to)
{
    return from.distanceTo(to) <= touchSlop;
}

bool isTouchTap(const MouseEvent& event)
{
    return event.fromTouch && isWithinTouchSlop(event.downPosition, event.position);
}

TouchScroller::TouchScroller(ScrollAxes axesToUse)
    : axes(axesToUse)
{
}

void TouchScroller::setAxes(ScrollAxes newAxes)
{
    axes = newAxes;
}

ScrollAxes TouchScroller::getAxes() const
{
    return axes;
}

bool TouchScroller::isScrollMovement(Point movement, ScrollAxes axes)
{
    auto across = std::abs(movement.x);
    auto upAndDown = std::abs(movement.y);

    switch (axes)
    {
        case ScrollAxes::vertical:
            return upAndDown > touchSlop && upAndDown > across;
        case ScrollAxes::horizontal:
            return across > touchSlop && across > upAndDown;
        case ScrollAxes::both:
            break;
    }

    return magnitude(movement) > touchSlop;
}

Point TouchScroller::alongAxes(Point point) const
{
    switch (gestureAxes)
    {
        case ScrollAxes::vertical:
            return {0.f, point.y};
        case ScrollAxes::horizontal:
            return {point.x, 0.f};
        case ScrollAxes::both:
            break;
    }

    return point;
}

Point TouchScroller::slopEdge(Point movement) const
{
    switch (gestureAxes)
    {
        case ScrollAxes::vertical:
            return {0.f, std::copysign(touchSlop, movement.y)};
        case ScrollAxes::horizontal:
            return {std::copysign(touchSlop, movement.x), 0.f};
        case ScrollAxes::both:
            break;
    }

    return scaled(movement.normalized(), touchSlop);
}

void TouchScroller::catchFling(double time)
{
    caughtVelocity = std::exchange(velocity, {});
    caughtAt = time;
    pressed = false;
    dragging = false;
}

void TouchScroller::press(Point position, double time)
{
    if (isFlinging())
        catchFling(time);

    pressed = true;
    dragging = false;
    gestureAxes = axes;
    downPosition = position;
    lastPosition = alongAxes(position);

    sampleCount = 0;
    nextSample = 0;
    addSample(position, time);
}

Point TouchScroller::drag(Point position, double time)
{
    if (!pressed)
        return {};

    addSample(position, time);

    if (!dragging)
    {
        auto movement = position - downPosition;

        if (!isScrollMovement(movement, gestureAxes))
            return {};

        if (time - caughtAt > longestRestKeepingCaughtFling)
            caughtVelocity = {};

        dragging = true;
        auto scrollStart = downPosition + slopEdge(movement);

        if (gestureAxes == ScrollAxes::both)
            gestureAxes = axesLockedBy(movement);

        lastPosition = alongAxes(scrollStart);
    }

    auto current = alongAxes(position);
    auto offset = lastPosition - current;
    lastPosition = current;

    return offset;
}

bool TouchScroller::release(Point position, double time)
{
    auto caught = std::exchange(caughtVelocity, {});

    if (!pressed)
        return false;

    addSample(position, time);

    pressed = false;

    auto wasDragging = dragging;
    dragging = false;

    if (!wasDragging)
        return false;

    auto speed = releaseVelocity(time);

    if (magnitude(speed) < minimumFlingVelocity)
        return false;

    if (time - caughtAt <= longestTouchKeepingCaughtFling)
        speed = {withCaughtSpeed(speed.x, caught.x),
                 withCaughtSpeed(speed.y, caught.y)};

    velocity = speed;

    if (auto size = magnitude(speed); size > maximumFlingVelocity)
        velocity = scaled(speed, maximumFlingVelocity / size);

    return true;
}

Point TouchScroller::advance(double seconds)
{
    if (!isFlinging() || seconds <= 0.0)
        return {};

    auto kept = speedKeptAfter(seconds);
    auto distance = scaled(velocity, (float) ((1.0 - kept) / flingDecayPerSecond));

    velocity = scaled(velocity, (float) kept);

    if (magnitude(velocity) < stoppingVelocity)
        velocity = {};

    return distance;
}

void TouchScroller::setVelocity(Point newVelocity)
{
    velocity = newVelocity;
}

void TouchScroller::stop()
{
    velocity = {};
    caughtVelocity = {};
}

void TouchScroller::stopHorizontally()
{
    velocity.x = 0.f;
    caughtVelocity.x = 0.f;
}

void TouchScroller::stopVertically()
{
    velocity.y = 0.f;
    caughtVelocity.y = 0.f;
}

bool TouchScroller::isDragging() const
{
    return dragging;
}

bool TouchScroller::isFlinging() const
{
    return velocity.x != 0.f || velocity.y != 0.f;
}

Point TouchScroller::getVelocity() const
{
    return velocity;
}

void TouchScroller::addSample(Point position, double time)
{
    samples[nextSample] = {position, time};
    nextSample = (nextSample + 1) % samples.size();
    sampleCount = std::min(sampleCount + 1, samples.size());
}

Point TouchScroller::releaseVelocity(double now) const
{
    auto newest = (nextSample + samples.size() - 1) % samples.size();
    const auto& last = samples[newest];
    auto oldest = last;

    for (auto age = 1; age < sampleCount; ++age)
    {
        auto index = (newest - age + samples.size()) % samples.size();
        const auto& sample = samples[index];

        if (now - sample.time > flingSampleWindow)
            break;

        oldest = sample;
    }

    auto elapsed = last.time - oldest.time;

    if (elapsed <= 0.0)
        return {};

    auto travelled = alongAxes(oldest.position - last.position);

    return {(float) (travelled.x / elapsed), (float) (travelled.y / elapsed)};
}

TouchScrolling::TouchScrolling(Component& ownerToUse, ScrollAxes axes)
    : owner(ownerToUse)
    , scroller(axes)
{
}

void TouchScrolling::setAxes(ScrollAxes newAxes)
{
    scroller.setAxes(newAxes);
}

void TouchScrolling::setOverscroll(OverscrollEdges edges, Point viewportSize)
{
    horizontalBand.configure(edges.left, edges.right, viewportSize.x);
    verticalBand.configure(edges.top, edges.bottom, viewportSize.y);
}

Point TouchScrolling::getOverscroll() const
{
    return {horizontalBand.getDisplacement(), verticalBand.getDisplacement()};
}

void TouchScrolling::catchFling(const MouseEvent& landing)
{
    pressStoppedFling = isFlinging();
    scroller.catchFling(landing.timestamp);
    horizontalBand.hold();
    verticalBand.hold();
    owner.stopAnimating();
}

void TouchScrolling::press(const MouseEvent& event)
{
    if (isFlinging())
        catchFling(event);

    scroller.press(event.position, event.timestamp);
}

float TouchScrolling::drag(const MouseEvent& event, float offset)
{
    return drag(event, Point {0.f, offset}).y;
}

Point TouchScrolling::drag(const MouseEvent& event, Point offset)
{
    return offset + scroller.drag(event.position, event.timestamp);
}

float TouchScrolling::drag(const MouseEvent& event, float offset, float maximum)
{
    return drag(event, Point {0.f, offset}, Point {0.f, maximum}).y;
}

Point TouchScrolling::drag(const MouseEvent& event, Point offset, Point maximum)
{
    auto travel = scroller.drag(event.position, event.timestamp);

    return {dragAlong(horizontalBand, travel.x, offset.x, maximum.x),
            dragAlong(verticalBand, travel.y, offset.y, maximum.y)};
}

bool TouchScrolling::release(const MouseEvent& event)
{
    auto wasTap = !scroller.isDragging() && !pressStoppedFling;
    pressStoppedFling = false;

    auto flung = scroller.release(event.position, event.timestamp);
    letGoOfOverscroll();

    if (flung || isSpringingBack())
        owner.startAnimating();

    return wasTap;
}

void TouchScrolling::letGoOfOverscroll()
{
    auto velocity = scroller.getVelocity();

    if (horizontalBand.isHeld())
    {
        horizontalBand.letGo(velocity.x);
        scroller.stopHorizontally();
    }

    if (verticalBand.isHeld())
    {
        verticalBand.letGo(velocity.y);
        scroller.stopVertically();
    }
}

void TouchScrolling::cancel()
{
    pressStoppedFling = false;
    scroller.stop();
    letGoOfOverscroll();

    if (isSpringingBack())
        owner.startAnimating();
    else
        owner.stopAnimating();
}

void TouchScrolling::stop()
{
    pressStoppedFling = false;
    scroller.stop();
    horizontalBand.clear();
    verticalBand.clear();
    owner.stopAnimating();
}

float TouchScrolling::advance(double seconds, float offset, float maximum)
{
    return advance(seconds, Point {0.f, offset}, Point {0.f, maximum}).y;
}

Point TouchScrolling::advance(double seconds, Point offset, Point maximum)
{
    auto speed = scroller.getVelocity();
    auto distance = scroller.advance(seconds);
    auto across = Coast {speed.x, seconds, distance.x};
    auto upAndDown = Coast {speed.y, seconds, distance.y};

    if (auto back = horizontalBand.advance(seconds); back && maximum.x > 0.f)
    {
        across = Coast::from(back->speed, back->secondsLeft);
        scroller.setVelocity({across.endSpeed(), scroller.getVelocity().y});
    }

    if (auto back = verticalBand.advance(seconds); back && maximum.y > 0.f)
    {
        upAndDown = Coast::from(back->speed, back->secondsLeft);
        scroller.setVelocity({scroller.getVelocity().x, upAndDown.endSpeed()});
    }

    auto wanted = offset + Point {across.distance, upAndDown.distance};
    auto clamped = Point {clampedTo(wanted.x, maximum.x),
                          clampedTo(wanted.y, maximum.y)};

    if (clamped.x != wanted.x)
    {
        scroller.stopHorizontally();
        overshootFrom(horizontalBand, across, offset.x, clamped.x);
    }

    if (clamped.y != wanted.y)
    {
        scroller.stopVertically();
        overshootFrom(verticalBand, upAndDown, offset.y, clamped.y);
    }

    return clamped;
}

bool TouchScrolling::isScrollDrag(const MouseEvent& event, float maximum)
{
    return isScrollDrag(event, Point {0.f, maximum});
}

bool TouchScrolling::isScrollDrag(const MouseEvent& event, Point maximum)
{
    if (maximum.x <= 0.f && maximum.y <= 0.f)
        return false;

    return TouchScroller::isScrollMovement(event.position - event.downPosition,
                                           axesWithRoom(maximum));
}

ScrollAxes TouchScrolling::axesWithRoom(Point maximum)
{
    auto across = maximum.x > 0.f;
    auto upAndDown = maximum.y > 0.f;

    if (across && upAndDown)
        return ScrollAxes::both;

    if (across)
        return ScrollAxes::horizontal;

    return ScrollAxes::vertical;
}

bool TouchScrolling::isFlinging() const
{
    return scroller.isFlinging() || isSpringingBack();
}

bool TouchScrolling::isSpringingBack() const
{
    return horizontalBand.isSpringing() || verticalBand.isSpringing();
}
} // namespace eacp::UI
