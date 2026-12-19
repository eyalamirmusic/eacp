#pragma once

#include "Gesture.h"

#include <eacp/Graphics/View/View.h>

namespace eacp::UI
{
struct TapEvent
{
    Point position;

    // The platform's click or tap count: 2 for the second tap of a double tap.
    int tapCount = 1;
};

// Recognised on the release, after the pressed component's mouseUp. Fails past
// the touch slop, on a second finger, or when another gesture wins first.
class TapGesture : public Gesture
{
public:
    using Gesture::Gesture;

    // Only taps of this count are reported; 0, the default, reports every tap.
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

// Began when the time is up, Changed as the finger then moves, Ended when it
// lifts. Recognising it sends the pressed component mouseCancel.
class LongPressGesture : public Gesture
{
public:
    using Gesture::Gesture;

    // Seconds; 0.5 by default.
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

    // Since the press, slop included.
    Point translation;
    Point delta;

    // Points per second over the last tenth of a second; zero when the fingers
    // had stopped, or the platform's events carry no time.
    Point velocity;

    int pointerCount = 1;
};

// Began once the centre of the fingers moves past the slop, Ended when fewer
// fingers are down than it needs. Runs alongside a pinch and a rotation.
class PanGesture : public Gesture
{
public:
    using Gesture::Gesture;

    // 1 to any by default.
    void setPointerRange(int minimum, int maximum);

    // In points; the touch slop by default.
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

    // Finger distance over its value when the second went down; a trackpad
    // pinch starts at 1.
    float scale = 1.f;

    // This event's factor alone, to multiply a running zoom by.
    float scaleStep = 1.f;

    // Midway between the fingers, or the pointer for a trackpad pinch.
    Point centre;
};

// Also takes the trackpad pinch (macOS, Windows precision touchpads) that no
// component's mouseMagnify took. Runs alongside a pan and a rotation.
class PinchGesture : public Gesture
{
public:
    using Gesture::Gesture;

    float getScale() const;

    std::function<void(const PinchEvent&)> onPinch = [](const PinchEvent&) {};

    // Called by the host, in this component's coordinates; returns whether it
    // took the step.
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

    // Radians since the second finger went down, clockwise positive; keeps
    // counting past a full turn.
    float angle = 0.f;

    float angleStep = 0.f;

    Point centre;
};

// Touch only. Runs alongside a pan and a pinch.
class RotationGesture : public Gesture
{
public:
    using Gesture::Gesture;

    // Radians; 0.1 by default.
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
