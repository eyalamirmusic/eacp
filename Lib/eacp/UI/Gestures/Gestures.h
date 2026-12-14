#pragma once

#include "Gesture.h"

#include <eacp/Graphics/View/View.h>

namespace eacp::UI
{
// The recognisers. Each is a member of the component it watches, constructed
// with it, and reports through one callback taking an event of its own; every
// position is in that component's coordinates.

struct TapEvent
{
    Point position;

    // 1 for a single tap, 2 for the second of a double tap, and on: the
    // platform's own count, so its double-click speed applies.
    int tapCount = 1;
};

// A press and release in about the same place, with one finger or the mouse.
// Recognised on the release, after the pressed component has had its mouseUp,
// so it takes nothing from a button it was pressed on. Fails if the pointer
// strays past the touch slop, a second finger comes down, or something else
// is recognised first -- a long press, say.
class TapGesture : public Gesture
{
public:
    using Gesture::Gesture;

    // Only taps of this count are reported -- 2 for a double tap. 0, the
    // default, reports every tap with its count.
    void setTapsRequired(int count);
    int getTapsRequired() const;

    std::function<void(const TapEvent&)> onTap = [](const TapEvent&) {};

protected:
    void pressed(const Tracked& pointer) override;
    void moved(const Tracked& pointer) override;
    void released(const Tracked& pointer) override;

private:
    int tapsRequired = 0;
};

struct LongPressEvent
{
    GesturePhase phase = GesturePhase::began;
    Point position;
    Point downPosition;
};

// One finger, or the mouse, held still for a while. Began when the time is up,
// then Changed as the finger moves -- it may wander anywhere once recognised --
// and Ended when it lifts. Recognising it takes the press from the component it
// was made on, which is sent mouseCancel, so a button held down this way does
// not click.
class LongPressGesture : public Gesture
{
public:
    using Gesture::Gesture;

    // Seconds held before it is recognised. 0.5 by default, UIKit's figure.
    void setMinimumDuration(double seconds);
    double getMinimumDuration() const;

    std::function<void(const LongPressEvent&)> onLongPress =
        [](const LongPressEvent&) {};

    bool isWaitingForTime() const override;

protected:
    void pressed(const Tracked& pointer) override;
    void moved(const Tracked& pointer) override;
    void released(const Tracked& pointer) override;
    void timePassed(double time) override;
    void cancelled() override;

private:
    void beginIfHeldLongEnough(double time);
    void report(GesturePhase phase);

    double minimumDuration = 0.5;
    Tracked held;
};

struct PanEvent
{
    GesturePhase phase = GesturePhase::began;

    // The centre of the fingers, or the mouse.
    Point position;

    // How far that centre has moved since the press, slop included, and since
    // the last event.
    Point translation;
    Point delta;

    // Points per second over the last tenth of a second: what a fling carries
    // on at. Zero on a release after the fingers had stopped, and on a
    // platform whose events carry no time.
    Point velocity;

    int pointerCount = 1;
};

// A drag. Began once the centre of the fingers has moved past the slop, then
// Changed on every move and Ended when fewer fingers are down than it needs. A
// finger added or lifted mid-pan moves the centre without moving the pan.
// Runs alongside a pinch and a rotation on the same component.
class PanGesture : public Gesture
{
public:
    using Gesture::Gesture;

    // How many fingers it takes: 1 to any by default. A two-finger pan leaves
    // one-finger drags to the component.
    void setPointerRange(int minimum, int maximum);

    // How far the centre moves before it is a pan; the touch slop by default.
    void setMinimumDistance(float points);

    Point getTranslation() const;

    std::function<void(const PanEvent&)> onPan = [](const PanEvent&) {};

protected:
    void pressed(const Tracked& pointer) override;
    void moved(const Tracked& pointer) override;
    void released(const Tracked& pointer) override;
    void cancelled() override;
    void reset() override;

private:
    struct Sample
    {
        double time = 0.0;
        Point translation;
    };

    bool movesContinuously() const override;
    bool countIsInRange(int count) const;
    void addSample(double time);
    Point velocityAt(double time) const;
    void report(GesturePhase phase, Point delta, double time);

    int minimumPointers = 1;
    int maximumPointers = 1000;
    float minimumDistance = -1.f;

    Point centre;
    Point translation;
    Vector<Sample> samples;
};

struct PinchEvent
{
    GesturePhase phase = GesturePhase::began;

    // The distance between the fingers over what it was when the second one
    // went down: 2 is twice as far apart. A trackpad pinch starts at 1.
    float scale = 1.f;

    // This event's factor alone, to multiply a running zoom by.
    float scaleStep = 1.f;

    // Midway between the fingers, or the pointer for a trackpad pinch.
    Point centre;
};

// Two fingers moving apart or together, Began once the distance between them
// has changed by more than the slop, and Ended when either lifts. On a trackpad
// (macOS, and Windows' precision touchpads) the system's own pinch arrives
// here too, offered after any component's mouseMagnify has turned it down.
// Runs alongside a pan and a rotation on the same component.
class PinchGesture : public Gesture
{
public:
    using Gesture::Gesture;

    float getScale() const;

    std::function<void(const PinchEvent&)> onPinch = [](const PinchEvent&) {};

    // A trackpad pinch step, in this component's coordinates: `phase` and
    // `step` as Graphics::MouseEvent's scrollPhase and magnifyScale. The host
    // calls it; answers whether it took the step.
    bool
        trackpadMagnify(eacp::Graphics::ScrollPhase phase, float step, Point centre);

protected:
    void pressed(const Tracked& pointer) override;
    void moved(const Tracked& pointer) override;
    void released(const Tracked& pointer) override;
    void cancelled() override;
    void reset() override;

private:
    bool movesContinuously() const override;
    float currentDistance() const;
    Point currentCentre() const;
    void report(GesturePhase phase, float step, Point centre);

    float startDistance = 0.f;
    float lastDistance = 0.f;
    float scale = 1.f;
    bool trackpadActive = false;
};

struct RotationEvent
{
    GesturePhase phase = GesturePhase::began;

    // Radians the line between the fingers has turned since the second one
    // went down, clockwise on screen positive. Keeps counting past a full turn.
    float angle = 0.f;

    // This event's turn alone.
    float angleStep = 0.f;

    Point centre;
};

// Two fingers turning around each other, Began once the line between them has
// turned more than a few degrees, Ended when either lifts. Runs alongside a pan
// and a pinch on the same component. Touch only: no platform's trackpad
// rotation reaches eacp yet.
class RotationGesture : public Gesture
{
public:
    using Gesture::Gesture;

    // Radians turned before it is recognised: 0.1 (about 6 degrees) by default.
    void setMinimumAngle(float radians);

    float getAngle() const;

    std::function<void(const RotationEvent&)> onRotate = [](const RotationEvent&) {};

protected:
    void pressed(const Tracked& pointer) override;
    void moved(const Tracked& pointer) override;
    void released(const Tracked& pointer) override;
    void cancelled() override;
    void reset() override;

private:
    bool movesContinuously() const override;
    float currentDirection() const;
    Point currentCentre() const;
    void report(GesturePhase phase, float step);

    float minimumAngle = 0.1f;
    float lastDirection = 0.f;
    float angle = 0.f;
};
} // namespace eacp::UI
