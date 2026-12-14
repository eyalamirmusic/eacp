#include "Gestures.h"

#include "../Widgets/TouchScroller.h"

#include <eacp/Core/Maths/Maths.h>

#include <cmath>
#include <limits>

namespace eacp::UI
{
namespace
{
constexpr auto everyPointer = std::numeric_limits<int>::min();

// How far back a pan's velocity looks: long enough to smooth one jittery
// event out, short enough that a finger which stopped before lifting flings
// nothing.
constexpr auto gestureVelocityWindow = 0.1;

float wrappedAngle(float radians)
{
    while (radians > Maths::pi)
        radians -= Maths::twoPi;

    while (radians < -Maths::pi)
        radians += Maths::twoPi;

    return radians;
}
} // namespace

void TapGesture::setTapsRequired(int count)
{
    tapsRequired = std::max(0, count);
}

int TapGesture::getTapsRequired() const
{
    return tapsRequired;
}

void TapGesture::pressed(const Tracked&)
{
    if (getPointerCount() > 1)
        fail();
}

void TapGesture::moved(const Tracked& pointer)
{
    if (!isWithinTouchSlop(pointer.downPosition, pointer.position))
        fail();
}

void TapGesture::released(const Tracked& pointer)
{
    auto countMatches = tapsRequired == 0 || pointer.tapCount == tapsRequired;

    if (!countMatches || !isWithinTouchSlop(pointer.downPosition, pointer.position))
    {
        fail();
        return;
    }

    if (!recognise())
        return;

    finish();
    onTap({pointer.position, pointer.tapCount});
}

void LongPressGesture::setMinimumDuration(double seconds)
{
    minimumDuration = std::max(0.0, seconds);
}

double LongPressGesture::getMinimumDuration() const
{
    return minimumDuration;
}

bool LongPressGesture::isWaitingForTime() const
{
    return isPossible() && getPointerCount() == 1;
}

void LongPressGesture::pressed(const Tracked& pointer)
{
    if (getPointerCount() == 1)
    {
        held = pointer;
        return;
    }

    if (isPossible())
        fail();
}

void LongPressGesture::moved(const Tracked& pointer)
{
    if (pointer.id != held.id)
        return;

    held = pointer;

    if (isActive())
    {
        report(GesturePhase::changed);
        return;
    }

    if (!isWithinTouchSlop(pointer.downPosition, pointer.position))
    {
        fail();
        return;
    }

    beginIfHeldLongEnough(pointer.time);
}

void LongPressGesture::released(const Tracked& pointer)
{
    if (pointer.id != held.id)
        return;

    held = pointer;

    if (!isActive())
    {
        fail();
        return;
    }

    finish();
    report(GesturePhase::ended);
}

void LongPressGesture::timePassed(double time)
{
    beginIfHeldLongEnough(time);
}

void LongPressGesture::cancelled()
{
    report(GesturePhase::cancelled);
}

void LongPressGesture::beginIfHeldLongEnough(double time)
{
    if (!isPossible() || getPointerCount() != 1)
        return;

    if (time - held.downTime < minimumDuration)
        return;

    if (recognise())
        report(GesturePhase::began);
}

void LongPressGesture::report(GesturePhase phase)
{
    onLongPress({phase, held.position, held.downPosition});
}

void PanGesture::setPointerRange(int minimum, int maximum)
{
    minimumPointers = std::max(1, minimum);
    maximumPointers = std::max(minimumPointers, maximum);
}

void PanGesture::setMinimumDistance(float points)
{
    minimumDistance = std::max(0.f, points);
}

Point PanGesture::getTranslation() const
{
    return translation;
}

bool PanGesture::movesContinuously() const
{
    return true;
}

bool PanGesture::countIsInRange(int count) const
{
    return count >= minimumPointers && count <= maximumPointers;
}

void PanGesture::reset()
{
    centre = {};
    translation = {};
    samples.clear();
}

void PanGesture::pressed(const Tracked& pointer)
{
    centre = centreOfPointers(everyPointer);
    addSample(pointer.time);

    if (isPossible() && getPointerCount() > maximumPointers)
        fail();
}

void PanGesture::moved(const Tracked& pointer)
{
    auto now = centreOfPointers(everyPointer);
    auto delta = now - centre;

    centre = now;
    translation = translation + delta;
    addSample(pointer.time);

    if (isActive())
    {
        report(GesturePhase::changed, delta, pointer.time);
        return;
    }

    auto distance = minimumDistance < 0.f ? touchSlop : minimumDistance;

    if (countIsInRange(getPointerCount()) && translation.length() > distance
        && recognise())
        report(GesturePhase::began, translation, pointer.time);
}

void PanGesture::released(const Tracked& pointer)
{
    auto remaining = getPointerCount() - 1;

    if (isActive() && remaining < minimumPointers)
    {
        addSample(pointer.time);
        finish();
        report(GesturePhase::ended, {}, pointer.time);
        return;
    }

    centre = centreOfPointers(pointer.id);
}

void PanGesture::cancelled()
{
    auto time = samples.empty() ? 0.0 : samples.back().time;
    report(GesturePhase::cancelled, {}, time);
}

void PanGesture::addSample(double time)
{
    samples.add({time, translation});
    samples.removeIndexesMatching(
        [&](const Sample& sample)
        { return sample.time < time - gestureVelocityWindow; });
}

Point PanGesture::velocityAt(double time) const
{
    if (samples.empty())
        return {};

    auto& first = samples.front();
    auto& last = samples.back();
    auto elapsed = last.time - first.time;

    if (elapsed <= 0.0 || last.time < time - gestureVelocityWindow)
        return {};

    auto moved = last.translation - first.translation;
    return {(float) (moved.x / elapsed), (float) (moved.y / elapsed)};
}

void PanGesture::report(GesturePhase phase, Point delta, double time)
{
    auto event = PanEvent {};

    event.phase = phase;
    event.position = centre;
    event.translation = translation;
    event.delta = delta;
    event.velocity = phase == GesturePhase::cancelled ? Point {} : velocityAt(time);
    event.pointerCount = getPointerCount();

    onPan(event);
}

float PinchGesture::getScale() const
{
    return scale;
}

bool PinchGesture::movesContinuously() const
{
    return true;
}

void PinchGesture::reset()
{
    startDistance = 0.f;
    lastDistance = 0.f;
    scale = 1.f;
}

float PinchGesture::currentDistance() const
{
    auto& pointers = getPointers();
    return pointers[0].position.distanceTo(pointers[1].position);
}

Point PinchGesture::currentCentre() const
{
    auto& pointers = getPointers();
    auto sum = pointers[0].position + pointers[1].position;
    return {sum.x * 0.5f, sum.y * 0.5f};
}

void PinchGesture::pressed(const Tracked&)
{
    if (getPointerCount() != 2)
        return;

    startDistance = currentDistance();
    lastDistance = startDistance;
    scale = 1.f;
}

void PinchGesture::moved(const Tracked& pointer)
{
    auto& pointers = getPointers();

    if (pointers.size() < 2
        || (pointer.id != pointers[0].id && pointer.id != pointers[1].id))
        return;

    auto distance = currentDistance();

    if (isPossible())
    {
        if (startDistance <= 0.f || std::abs(distance - startDistance) <= touchSlop
            || !recognise())
            return;

        lastDistance = distance;
        scale = distance / startDistance;
        report(GesturePhase::began, scale, currentCentre());
        return;
    }

    auto newScale = distance / startDistance;
    auto step = scale > 0.f ? newScale / scale : 1.f;

    lastDistance = distance;
    scale = newScale;
    report(GesturePhase::changed, step, currentCentre());
}

void PinchGesture::released(const Tracked& pointer)
{
    auto& pointers = getPointers();

    if (!isActive() || pointers.size() < 2
        || (pointer.id != pointers[0].id && pointer.id != pointers[1].id))
        return;

    auto centre = currentCentre();
    finish();
    report(GesturePhase::ended, 1.f, centre);
}

void PinchGesture::cancelled()
{
    auto& pointers = getPointers();
    auto centre = pointers.size() >= 2 ? currentCentre() : Point {};

    report(GesturePhase::cancelled, 1.f, centre);
}

bool PinchGesture::trackpadMagnify(eacp::Graphics::ScrollPhase phase,
                                   float step,
                                   Point centre)
{
    using Phase = eacp::Graphics::ScrollPhase;

    if (phase == Phase::Began)
    {
        if (!isEnabled() || isActive() || getPointerCount() > 0 || !shouldBegin())
            return false;

        trackpadActive = true;
        scale = step;
        report(GesturePhase::began, step, centre);
        return true;
    }

    if (!trackpadActive)
        return false;

    scale *= step;

    if (phase == Phase::Changed)
    {
        report(GesturePhase::changed, step, centre);
        return true;
    }

    trackpadActive = false;
    report(GesturePhase::ended, step, centre);
    return true;
}

void PinchGesture::report(GesturePhase phase, float step, Point centre)
{
    onPinch({phase, scale, step, centre});
}

void RotationGesture::setMinimumAngle(float radians)
{
    minimumAngle = std::max(0.f, radians);
}

float RotationGesture::getAngle() const
{
    return angle;
}

bool RotationGesture::movesContinuously() const
{
    return true;
}

void RotationGesture::reset()
{
    lastDirection = 0.f;
    angle = 0.f;
}

float RotationGesture::currentDirection() const
{
    auto& pointers = getPointers();
    auto line = pointers[1].position - pointers[0].position;
    return std::atan2(line.y, line.x);
}

Point RotationGesture::currentCentre() const
{
    auto& pointers = getPointers();
    auto sum = pointers[0].position + pointers[1].position;
    return {sum.x * 0.5f, sum.y * 0.5f};
}

void RotationGesture::pressed(const Tracked&)
{
    if (getPointerCount() != 2)
        return;

    lastDirection = currentDirection();
    angle = 0.f;
}

void RotationGesture::moved(const Tracked& pointer)
{
    auto& pointers = getPointers();

    if (pointers.size() < 2
        || (pointer.id != pointers[0].id && pointer.id != pointers[1].id))
        return;

    auto direction = currentDirection();
    auto step = wrappedAngle(direction - lastDirection);

    lastDirection = direction;
    angle += step;

    if (isActive())
    {
        report(GesturePhase::changed, step);
        return;
    }

    if (std::abs(angle) > minimumAngle && recognise())
        report(GesturePhase::began, angle);
}

void RotationGesture::released(const Tracked& pointer)
{
    auto& pointers = getPointers();

    if (!isActive() || pointers.size() < 2
        || (pointer.id != pointers[0].id && pointer.id != pointers[1].id))
        return;

    finish();
    report(GesturePhase::ended, 0.f);
}

void RotationGesture::cancelled()
{
    report(GesturePhase::cancelled, 0.f);
}

void RotationGesture::report(GesturePhase phase, float step)
{
    auto& pointers = getPointers();
    auto centre = pointers.size() >= 2 ? currentCentre() : Point {};

    onRotate({phase, angle, step, centre});
}
} // namespace eacp::UI
