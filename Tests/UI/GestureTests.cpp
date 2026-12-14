#include "Common.h"

#include <NanoTest/NanoTest.h>

#include <cmath>

// Gestures fed synthetic pointers: first a recogniser alone, then several
// settling one press in a GestureArena, then a ComponentHost turning mouse and
// touch events into pointers beside the components' own handlers. Every event
// carries its own time and the host's clock is stepped by hand, so the same
// sequence always gives the same answer, and nothing is rendered.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace GestureTests
{
namespace
{
GesturePointer pointer(int id, Point position, double time, int tapCount = 1)
{
    return {.id = id, .position = position, .time = time, .tapCount = tapCount};
}

struct Phases
{
    void add(GesturePhase phase) { seen.add(phase); }

    int count(GesturePhase phase) const
    {
        return seen.countIf([&](GesturePhase p) { return p == phase; });
    }

    bool startsWith(GesturePhase phase) const
    {
        return !seen.empty() && seen.front() == phase;
    }

    bool endsWith(GesturePhase phase) const
    {
        return !seen.empty() && seen.back() == phase;
    }

    Vector<GesturePhase> seen;
};

// A component that records every mouse event its own handlers are sent.
struct Pad final : Component
{
    Pad() { setInterceptsMouseClicks(true); }

    void mouseDown(const MouseEvent&) override { ++downs; }
    void mouseDrag(const MouseEvent&) override { ++drags; }
    void mouseUp(const MouseEvent&) override { ++ups; }
    void mouseCancel(const MouseEvent&) override { ++cancels; }

    int downs = 0;
    int drags = 0;
    int ups = 0;
    int cancels = 0;
};

eacp::Graphics::TouchEvent
    finger(int id, Point position, double time, eacp::Graphics::TouchPhase phase)
{
    auto event = eacp::Graphics::TouchEvent {};

    event.id = id;
    event.pos = position;
    event.downPos = position;
    event.phase = phase;
    event.timestamp = time;

    return event;
}

using TouchPhase = eacp::Graphics::TouchPhase;
} // namespace

// ---------------------------------------------------------------- recognisers

auto tTap = test("Gestures/aTapReportsWhereAndHowMany") = []
{
    auto pad = Pad {};
    auto tap = TapGesture {pad};
    auto taps = Vector<TapEvent> {};
    tap.onTap = [&](const TapEvent& event) { taps.add(event); };

    tap.pointerDown(pointer(1, {10.f, 10.f}, 0.0));
    tap.pointerMoved(pointer(1, {13.f, 12.f}, 0.05));
    tap.pointerUp(pointer(1, {13.f, 12.f}, 0.1));

    tap.pointerDown(pointer(1, {13.f, 12.f}, 0.2, 2));
    tap.pointerUp(pointer(1, {13.f, 12.f}, 0.25, 2));

    check(taps.size() == 2);
    check(taps[0].tapCount == 1 && taps[1].tapCount == 2);
    check(taps[0].position.x == 13.f && taps[0].position.y == 12.f);
    check(pad.getInterceptsMouseClicks(), "a gesture makes its component a target");
};

auto tTapSlop = test("Gestures/aTapThatStraysPastTheSlopIsNoTap") = []
{
    auto pad = Pad {};
    auto tap = TapGesture {pad};
    auto taps = 0;
    tap.onTap = [&](const TapEvent&) { ++taps; };

    tap.pointerDown(pointer(1, {10.f, 10.f}, 0.0));
    tap.pointerMoved(pointer(1, {10.f + touchSlop + 1.f, 10.f}, 0.05));
    tap.pointerMoved(pointer(1, {10.f, 10.f}, 0.08));
    tap.pointerUp(pointer(1, {10.f, 10.f}, 0.1));

    check(taps == 0, "coming back does not make it a tap again");

    tap.pointerDown(pointer(1, {10.f, 10.f}, 0.2));
    tap.pointerUp(pointer(1, {10.f, 10.f}, 0.3));

    check(taps == 1, "the next press starts afresh");
};

auto tDoubleTap = test("Gestures/aDoubleTapGestureIgnoresSingleTaps") = []
{
    auto pad = Pad {};
    auto tap = TapGesture {pad};
    tap.setTapsRequired(2);
    auto taps = 0;
    tap.onTap = [&](const TapEvent&) { ++taps; };

    tap.pointerDown(pointer(1, {10.f, 10.f}, 0.0, 1));
    tap.pointerUp(pointer(1, {10.f, 10.f}, 0.05, 1));
    check(taps == 0);

    tap.pointerDown(pointer(1, {10.f, 10.f}, 0.15, 2));
    tap.pointerUp(pointer(1, {10.f, 10.f}, 0.2, 2));
    check(taps == 1);
};

auto tTapTwoFingers = test("Gestures/aSecondFingerIsNoTap") = []
{
    auto pad = Pad {};
    auto tap = TapGesture {pad};
    auto taps = 0;
    tap.onTap = [&](const TapEvent&) { ++taps; };

    tap.pointerDown(pointer(1, {10.f, 10.f}, 0.0));
    tap.pointerDown(pointer(2, {50.f, 10.f}, 0.01));
    tap.pointerUp(pointer(1, {10.f, 10.f}, 0.05));
    tap.pointerUp(pointer(2, {50.f, 10.f}, 0.06));

    check(taps == 0);
};

auto tLongPress = test("Gestures/aLongPressBeginsWhenHeldLongEnough") = []
{
    auto pad = Pad {};
    auto press = LongPressGesture {pad};
    auto phases = Phases {};
    auto last = LongPressEvent {};
    press.onLongPress = [&](const LongPressEvent& event)
    {
        phases.add(event.phase);
        last = event;
    };

    check(!press.isWaitingForTime());

    press.pointerDown(pointer(1, {20.f, 20.f}, 10.0));
    check(press.isWaitingForTime());

    press.advanceTime(10.3);
    check(phases.seen.empty(), "not yet");

    press.pointerMoved(pointer(1, {22.f, 21.f}, 10.4));
    press.advanceTime(10.5);
    check(phases.startsWith(GesturePhase::began));
    check(press.isActive() && !press.isWaitingForTime());

    press.pointerMoved(pointer(1, {120.f, 20.f}, 10.6));
    check(phases.count(GesturePhase::changed) == 1, "free to wander once begun");
    check(last.position.x == 120.f && last.downPosition.x == 20.f);

    press.pointerUp(pointer(1, {120.f, 20.f}, 10.7));
    check(phases.endsWith(GesturePhase::ended));
    check(phases.seen.size() == 3);
};

auto tLongPressMoved =
    test("Gestures/aLongPressFailsIfTheFingerMovesOrLiftsTooSoon") = []
{
    auto pad = Pad {};
    auto press = LongPressGesture {pad};
    press.setMinimumDuration(1.0);
    auto began = 0;
    press.onLongPress = [&](const LongPressEvent&) { ++began; };

    press.pointerDown(pointer(1, {20.f, 20.f}, 0.0));
    press.pointerMoved(pointer(1, {20.f, 20.f + touchSlop + 1.f}, 0.5));
    check(!press.isWaitingForTime());
    press.advanceTime(2.0);
    press.pointerUp(pointer(1, {20.f, 20.f}, 2.0));

    press.pointerDown(pointer(1, {20.f, 20.f}, 3.0));
    press.pointerUp(pointer(1, {20.f, 20.f}, 3.5));
    press.advanceTime(5.0);

    check(began == 0);
};

auto tLongPressLateEvent =
    test("Gestures/aLongPressHeardOfOnlyByALateMoveStillBegins") = []
{
    auto pad = Pad {};
    auto press = LongPressGesture {pad};
    auto began = 0;
    press.onLongPress = [&](const LongPressEvent& event)
    { began += event.phase == GesturePhase::began ? 1 : 0; };

    press.pointerDown(pointer(1, {20.f, 20.f}, 0.0));
    press.pointerMoved(pointer(1, {21.f, 20.f}, 0.6));

    check(began == 1);
};

auto tPan = test("Gestures/aPanBeginsPastTheSlopAndCarriesItsVelocity") = []
{
    auto pad = Pad {};
    auto pan = PanGesture {pad};
    auto phases = Phases {};
    auto events = Vector<PanEvent> {};
    pan.onPan = [&](const PanEvent& event)
    {
        phases.add(event.phase);
        events.add(event);
    };

    pan.pointerDown(pointer(1, {0.f, 0.f}, 0.0));
    pan.pointerMoved(pointer(1, {5.f, 0.f}, 0.01));
    check(events.empty(), "inside the slop");

    auto time = 0.01;

    for (auto x = 10.f; x <= 100.f; x += 10.f)
    {
        time += 0.01;
        pan.pointerMoved(pointer(1, {x, 0.f}, time));
    }

    pan.pointerUp(pointer(1, {100.f, 0.f}, time));

    check(phases.startsWith(GesturePhase::began));
    check(phases.endsWith(GesturePhase::ended));
    check(events.front().translation.x == 10.f, "the slop is part of the pan");

    auto summed = 0.f;

    for (auto& event: events)
        summed += event.delta.x;

    check(isNear(summed, 100.f), "deltas add up to the translation");
    check(isNear(events.back().translation.x, 100.f));
    check(events.back().velocity.x > 940.f && events.back().velocity.x < 1010.f,
          "about 10 points every 10 ms, over the last tenth of a second");
    check(events.back().velocity.y == 0.f);
};

auto tPanStopped = test("Gestures/aPanLetGoAfterStoppingFlingsNothing") = []
{
    auto pad = Pad {};
    auto pan = PanGesture {pad};
    auto last = PanEvent {};
    pan.onPan = [&](const PanEvent& event) { last = event; };

    pan.pointerDown(pointer(1, {0.f, 0.f}, 0.0));
    pan.pointerMoved(pointer(1, {0.f, 50.f}, 0.05));
    pan.pointerMoved(pointer(1, {0.f, 60.f}, 0.1));
    pan.pointerUp(pointer(1, {0.f, 60.f}, 0.5));

    check(last.phase == GesturePhase::ended);
    check(last.velocity.x == 0.f && last.velocity.y == 0.f);
};

auto tPanSecondFinger = test("Gestures/aFingerAddedMidPanDoesNotJumpIt") = []
{
    auto pad = Pad {};
    auto pan = PanGesture {pad};
    auto last = PanEvent {};
    pan.onPan = [&](const PanEvent& event) { last = event; };

    pan.pointerDown(pointer(1, {0.f, 0.f}, 0.0));
    pan.pointerMoved(pointer(1, {20.f, 0.f}, 0.1));
    check(last.phase == GesturePhase::began);

    pan.pointerDown(pointer(2, {200.f, 0.f}, 0.2));
    pan.pointerMoved(pointer(2, {210.f, 0.f}, 0.3));

    check(last.phase == GesturePhase::changed);
    check(isNear(last.translation.x, 25.f), "the centre moved half the finger's 10");
    check(last.pointerCount == 2);

    pan.pointerUp(pointer(2, {210.f, 0.f}, 0.4));
    check(pan.isActive(), "one finger still pans");

    pan.pointerMoved(pointer(1, {30.f, 0.f}, 0.5));
    check(isNear(last.translation.x, 35.f), "lifting a finger moved nothing either");
};

auto tPanTwoFingers = test("Gestures/aTwoFingerPanLeavesOneFingerAlone") = []
{
    auto pad = Pad {};
    auto pan = PanGesture {pad};
    pan.setPointerRange(2, 2);
    auto phases = Phases {};
    pan.onPan = [&](const PanEvent& event) { phases.add(event.phase); };

    pan.pointerDown(pointer(1, {0.f, 0.f}, 0.0));
    pan.pointerMoved(pointer(1, {50.f, 0.f}, 0.1));
    check(phases.seen.empty());
    pan.pointerUp(pointer(1, {50.f, 0.f}, 0.2));

    pan.pointerDown(pointer(1, {0.f, 0.f}, 1.0));
    pan.pointerDown(pointer(2, {0.f, 40.f}, 1.0));
    pan.pointerMoved(pointer(1, {30.f, 0.f}, 1.1));
    pan.pointerMoved(pointer(2, {30.f, 40.f}, 1.1));
    check(phases.startsWith(GesturePhase::began));

    pan.pointerUp(pointer(2, {30.f, 40.f}, 1.2));
    check(phases.endsWith(GesturePhase::ended), "below its minimum");
    pan.pointerUp(pointer(1, {30.f, 0.f}, 1.2));
};

auto tPinch = test("Gestures/aPinchScalesByTheDistanceBetweenTwoFingers") = []
{
    auto pad = Pad {};
    auto pinch = PinchGesture {pad};
    auto phases = Phases {};
    auto product = 1.f;
    auto last = PinchEvent {};
    pinch.onPinch = [&](const PinchEvent& event)
    {
        phases.add(event.phase);
        product *= event.scaleStep;
        last = event;
    };

    pinch.pointerDown(pointer(1, {100.f, 100.f}, 0.0));
    pinch.pointerMoved(pointer(1, {80.f, 100.f}, 0.05));
    check(phases.seen.empty(), "one finger is no pinch");

    pinch.pointerDown(pointer(2, {120.f, 100.f}, 0.1));
    pinch.pointerMoved(pointer(2, {125.f, 100.f}, 0.15));
    check(phases.seen.empty(), "inside the slop");

    pinch.pointerMoved(pointer(1, {60.f, 100.f}, 0.2));
    pinch.pointerMoved(pointer(2, {140.f, 100.f}, 0.25));

    check(phases.startsWith(GesturePhase::began));
    check(isNear(last.scale, 2.f), "40 apart to 80");
    check(isNear(product, last.scale), "the steps multiply to the scale");
    check(isNear(last.centre.x, 100.f) && isNear(last.centre.y, 100.f));

    pinch.pointerUp(pointer(1, {60.f, 100.f}, 0.3));
    check(phases.endsWith(GesturePhase::ended));
    check(isNear(pinch.getScale(), 2.f));
};

auto tTrackpadPinch = test("Gestures/aTrackpadPinchArrivesAsAPinch") = []
{
    using Phase = eacp::Graphics::ScrollPhase;

    auto pad = Pad {};
    auto pinch = PinchGesture {pad};
    auto phases = Phases {};
    pinch.onPinch = [&](const PinchEvent& event) { phases.add(event.phase); };

    check(!pinch.trackpadMagnify(Phase::Changed, 1.1f, {}), "nothing begun");
    check(pinch.trackpadMagnify(Phase::Began, 1.f, {5.f, 5.f}));
    check(pinch.trackpadMagnify(Phase::Changed, 1.5f, {5.f, 5.f}));
    check(pinch.trackpadMagnify(Phase::Changed, 2.f, {5.f, 5.f}));
    check(pinch.trackpadMagnify(Phase::Ended, 1.f, {5.f, 5.f}));

    check(phases.seen.size() == 4);
    check(phases.endsWith(GesturePhase::ended));
    check(isNear(pinch.getScale(), 3.f));
};

auto tRotation = test("Gestures/aRotationFollowsTheLineBetweenTwoFingers") = []
{
    auto pad = Pad {};
    auto rotation = RotationGesture {pad};
    auto phases = Phases {};
    auto last = RotationEvent {};
    rotation.onRotate = [&](const RotationEvent& event)
    {
        phases.add(event.phase);
        last = event;
    };

    rotation.pointerDown(pointer(1, {0.f, 0.f}, 0.0));
    rotation.pointerDown(pointer(2, {100.f, 0.f}, 0.0));

    // The second finger swept a quarter turn round the first, in steps, which
    // is clockwise on a y-down screen.
    for (auto step = 1; step <= 9; ++step)
    {
        auto angle = Maths::halfPi * (float) step / 9.f;
        rotation.pointerMoved(pointer(
            2, {100.f * std::cos(angle), 100.f * std::sin(angle)}, step * 0.01));
    }

    check(phases.startsWith(GesturePhase::began));
    check(isNear(last.angle, Maths::halfPi, 1e-3f));
    check(last.angle > 0.f, "clockwise is positive");

    // On past a half turn, which atan2 would wrap.
    for (auto step = 10; step <= 27; ++step)
    {
        auto angle = Maths::halfPi * (float) step / 9.f;
        rotation.pointerMoved(pointer(
            2, {100.f * std::cos(angle), 100.f * std::sin(angle)}, step * 0.01));
    }

    check(isNear(rotation.getAngle(), 3.f * Maths::halfPi, 1e-3f),
          "and keeps counting");

    rotation.pointerUp(pointer(2, {0.f, -100.f}, 0.3));
    check(phases.endsWith(GesturePhase::ended));
};

auto tRotationThreshold = test("Gestures/aSmallTurnIsNoRotation") = []
{
    auto pad = Pad {};
    auto rotation = RotationGesture {pad};
    auto calls = 0;
    rotation.onRotate = [&](const RotationEvent&) { ++calls; };

    rotation.pointerDown(pointer(1, {0.f, 0.f}, 0.0));
    rotation.pointerDown(pointer(2, {100.f, 0.f}, 0.0));
    rotation.pointerMoved(pointer(2, {100.f, 5.f}, 0.1));

    check(calls == 0, "three degrees");
};

auto tCancel = test("Gestures/aCancelledPanReportsItAndSitsOutThePress") = []
{
    auto pad = Pad {};
    auto pan = PanGesture {pad};
    auto phases = Phases {};
    pan.onPan = [&](const PanEvent& event) { phases.add(event.phase); };

    pan.pointerDown(pointer(1, {0.f, 0.f}, 0.0));
    pan.pointerMoved(pointer(1, {20.f, 0.f}, 0.1));
    pan.cancel();

    check(phases.endsWith(GesturePhase::cancelled));
    check(!pan.isActive());

    pan.pointerMoved(pointer(1, {60.f, 0.f}, 0.2));
    pan.pointerUp(pointer(1, {60.f, 0.f}, 0.3));
    check(phases.seen.size() == 2, "nothing more from that press");

    pan.pointerDown(pointer(1, {0.f, 0.f}, 1.0));
    pan.pointerMoved(pointer(1, {20.f, 0.f}, 1.1));
    check(phases.endsWith(GesturePhase::began), "the next press is its own");
};

auto tShouldBegin = test("Gestures/shouldBeginCanTurnAGestureDown") = []
{
    auto pad = Pad {};
    auto pan = PanGesture {pad};
    auto began = 0;
    pan.onPan = [&](const PanEvent&) { ++began; };
    pan.shouldBegin = [&]
    {
        auto moved = pan.getTranslation();
        return std::abs(moved.x) > std::abs(moved.y);
    };

    pan.pointerDown(pointer(1, {0.f, 0.f}, 0.0));
    pan.pointerMoved(pointer(1, {0.f, 30.f}, 0.1));
    pan.pointerMoved(pointer(1, {60.f, 30.f}, 0.2));
    pan.pointerUp(pointer(1, {60.f, 30.f}, 0.3));
    check(began == 0, "vertical at the moment it would begin, so never");

    pan.pointerDown(pointer(1, {0.f, 0.f}, 1.0));
    pan.pointerMoved(pointer(1, {30.f, 0.f}, 1.1));
    check(began == 1);
};

auto tDisable = test("Gestures/disablingARunningGestureCancelsIt") = []
{
    auto pad = Pad {};
    auto pan = PanGesture {pad};
    auto phases = Phases {};
    pan.onPan = [&](const PanEvent& event) { phases.add(event.phase); };

    pan.pointerDown(pointer(1, {0.f, 0.f}, 0.0));
    pan.pointerMoved(pointer(1, {20.f, 0.f}, 0.1));
    pan.setEnabled(false);
    check(phases.endsWith(GesturePhase::cancelled));

    pan.pointerUp(pointer(1, {20.f, 0.f}, 0.2));
    pan.pointerDown(pointer(1, {0.f, 0.f}, 1.0));
    pan.pointerMoved(pointer(1, {40.f, 0.f}, 1.1));
    check(phases.seen.size() == 2, "and it hears nothing while off");
};

// --------------------------------------------------------------------- arena

auto tTogether = test("GestureArena/panPinchAndRotateRunTogetherOnOneComponent") = []
{
    auto pad = Pad {};
    auto pan = PanGesture {pad};
    auto pinch = PinchGesture {pad};
    auto rotation = RotationGesture {pad};

    auto arena = GestureArena {};
    auto candidates = pad.getGestures();

    arena.pointerDown(pointer(1, {0.f, 0.f}, 0.0), candidates);
    arena.pointerDown(pointer(2, {100.f, 0.f}, 0.0), candidates);

    // Apart, round and across at once.
    arena.pointerMoved(pointer(1, {-20.f, 20.f}, 0.1));
    arena.pointerMoved(pointer(2, {140.f, 60.f}, 0.1));

    check(pan.isActive());
    check(pinch.isActive());
    check(rotation.isActive());

    arena.pointerUp(pointer(1, {-20.f, 20.f}, 0.2));
    arena.pointerUp(pointer(2, {140.f, 60.f}, 0.2));
    check(!arena.hasPointers());
};

auto tLongPressBeatsTap = test("GestureArena/aLongPressTakesThePressFromATap") = []
{
    auto pad = Pad {};
    auto tap = TapGesture {pad};
    auto press = LongPressGesture {pad};
    auto taps = 0;
    auto presses = 0;
    tap.onTap = [&](const TapEvent&) { ++taps; };
    press.onLongPress = [&](const LongPressEvent& event)
    { presses += event.phase == GesturePhase::began ? 1 : 0; };

    auto arena = GestureArena {};

    arena.pointerDown(pointer(1, {10.f, 10.f}, 0.0), pad.getGestures());
    arena.advanceTime(0.2);
    arena.pointerUp(pointer(1, {10.f, 10.f}, 0.2));
    check(taps == 1 && presses == 0, "a quick press is a tap");

    arena.pointerDown(pointer(1, {10.f, 10.f}, 1.0), pad.getGestures());
    check(arena.isWaitingForTime());
    arena.advanceTime(1.6);
    arena.pointerUp(pointer(1, {10.f, 10.f}, 1.7));
    check(presses == 1);
    check(taps == 1, "a long one is not");
};

auto tNearestWins = test("GestureArena/theNearestComponentsGestureWins") = []
{
    auto board = Pad {};
    auto card = Pad {};
    board.setBounds({0.f, 0.f, 400.f, 400.f});
    board.addAndMakeVisible(card);
    card.setBounds({100.f, 100.f, 100.f, 100.f});

    auto boardPan = PanGesture {board};
    auto cardPan = PanGesture {card};
    auto cardStart = PanEvent {};
    cardPan.onPan = [&](const PanEvent& event)
    {
        if (event.phase == GesturePhase::began)
            cardStart = event;
    };

    auto candidates = Vector<Gesture*> {&cardPan, &boardPan};
    auto arena = GestureArena {};

    arena.pointerDown(pointer(1, {150.f, 150.f}, 0.0), candidates);
    arena.pointerMoved(pointer(1, {180.f, 150.f}, 0.1));

    check(cardPan.isActive());
    check(!boardPan.isActive());
    check(cardStart.position.x == 80.f, "in the card's own coordinates");

    arena.pointerUp(pointer(1, {180.f, 150.f}, 0.2));
};

auto tCancelInside =
    test("GestureArena/cancelInsideSparesTheSubtreesOwnGestures") = []
{
    auto outer = Pad {};
    auto inner = Pad {};
    outer.addAndMakeVisible(inner);

    auto outerPress = LongPressGesture {outer};
    auto innerPress = LongPressGesture {inner};
    auto arena = GestureArena {};

    arena.pointerDown(pointer(1, {0.f, 0.f}, 0.0), {&innerPress, &outerPress});
    arena.cancelInside(outer);
    arena.advanceTime(1.0);

    check(outerPress.isActive());
    check(!innerPress.isActive());
};

auto tDestroyed = test("GestureArena/aGestureDestroyedMidPressIsForgotten") = []
{
    auto pad = Pad {};
    auto pan = makeOwned<PanGesture>(pad);
    auto pinch = PinchGesture {pad};
    auto arena = GestureArena {};

    arena.pointerDown(pointer(1, {0.f, 0.f}, 0.0), pad.getGestures());
    arena.pointerMoved(pointer(1, {30.f, 0.f}, 0.1));
    check(pan->isActive());

    pan.reset();
    check(pad.getGestures().size() == 1);

    arena.pointerMoved(pointer(1, {60.f, 0.f}, 0.2));
    arena.pointerUp(pointer(1, {60.f, 0.f}, 0.3));
    check(!arena.hasPointers());
};

// ---------------------------------------------------------------------- host

namespace
{
struct Canvas final : Component
{
    Canvas()
    {
        addAndMakeVisible(pad);
        addAndMakeVisible(slider);
    }

    void resized() override
    {
        pad.setBounds({100.f, 100.f, 100.f, 100.f});
        slider.setBounds({0.f, 300.f, 200.f, 40.f});
    }

    Pad pad;
    Slider slider;
};

struct HostHarness
{
    HostHarness()
    {
        host.setAnimationClockEnabled(false);
        host.setBounds({0.f, 0.f, 400.f, 400.f});
        host.root.setBounds({0.f, 0.f, 400.f, 400.f});
    }

    void press(Point position) { host.mouseDown(touchAt(position, time)); }

    void drag(Point position)
    {
        time += 0.016;
        host.mouseDragged(touchAt(position, time));
    }

    void release(Point position)
    {
        time += 0.016;
        host.mouseUp(touchAt(position, time));
    }

    HostFor<Canvas> host;
    double time = 1.0;
};
} // namespace

auto tHostTap = test("GestureHost/aTapFiresAfterTheComponentsOwnClick") = []
{
    auto harness = HostHarness {};
    auto& pad = harness.host.root.pad;
    auto tap = TapGesture {pad};
    auto seen = Vector<int> {};
    tap.onTap = [&](const TapEvent& event)
    {
        seen.add(pad.ups);
        check(event.position.x == 10.f && event.position.y == 20.f);
    };

    harness.host.mouseDown(mouseAt({110.f, 120.f}));
    harness.host.mouseUp(mouseAt({110.f, 120.f}));

    check(pad.downs == 1 && pad.ups == 1 && pad.cancels == 0);
    check(seen.size() == 1 && seen[0] == 1, "the tap came after the mouseUp");
};

auto tHostPanTakesPress = test("GestureHost/aPanTakesThePressFromItsComponent") = []
{
    auto harness = HostHarness {};
    auto& pad = harness.host.root.pad;
    auto pan = PanGesture {pad};
    auto phases = Phases {};
    pan.onPan = [&](const PanEvent& event) { phases.add(event.phase); };

    harness.press({110.f, 110.f});
    harness.drag({114.f, 110.f});
    check(pad.drags == 1, "inside the slop the component drags");

    harness.drag({130.f, 110.f});
    check(phases.startsWith(GesturePhase::began));
    check(pad.cancels == 1 && pad.drags == 1, "then the pan has it");

    harness.drag({150.f, 110.f});
    harness.release({150.f, 110.f});

    check(pad.drags == 1 && pad.ups == 0);
    check(phases.endsWith(GesturePhase::ended));
};

auto tHostSlider = test("GestureHost/aSliderInsideAPannedComponentStillSlides") = []
{
    auto harness = HostHarness {};
    auto& root = harness.host.root;
    auto pan = PanGesture {root};
    auto pans = 0;
    pan.onPan = [&](const PanEvent&) { ++pans; };

    root.slider.setValue(0.f);

    harness.press({20.f, 320.f});
    harness.drag({60.f, 322.f});
    harness.drag({120.f, 322.f});
    harness.release({120.f, 322.f});

    check(pans == 0, "along the slider, the slider's");
    check(root.slider.getValue() > 0.f);

    auto before = root.slider.getValue();

    harness.press({120.f, 320.f});
    harness.drag({121.f, 360.f});
    harness.drag({122.f, 390.f});
    harness.release({122.f, 390.f});

    check(pans > 0, "across it, the pan's");
    check(isNear(root.slider.getValue(), before), "and the slider is put back");
};

auto tHostLongPress = test("GestureHost/aLongPressRunsOnTheHostsClock") = []
{
    auto harness = HostHarness {};
    auto& pad = harness.host.root.pad;
    auto press = LongPressGesture {pad};
    auto phases = Phases {};
    press.onLongPress = [&](const LongPressEvent& event)
    { phases.add(event.phase); };

    harness.press({150.f, 150.f});
    harness.host.advanceAnimations(0.3);
    check(phases.seen.empty());

    harness.host.advanceAnimations(0.3);
    check(phases.startsWith(GesturePhase::began));
    check(pad.cancels == 1, "the press is the long press's now");

    harness.release({150.f, 150.f});
    check(pad.ups == 0);
    check(phases.endsWith(GesturePhase::ended));
};

auto tHostTakesTouches =
    test("GestureHost/aHostTakesTouchesOnceItsTreeHasAGesture") = []
{
    auto plain = HostFor<Pad> {};
    check(!plain.getProperties().handlesTouchEvents, "fingers arrive as the mouse");

    auto harness = HostHarness {};
    check(!harness.host.getProperties().handlesTouchEvents);

    auto pinch = PinchGesture {harness.host.root.pad};
    check(harness.host.getProperties().handlesTouchEvents);

    auto later = Pad {};
    auto tap = TapGesture {later};
    auto other = HostFor<Component> {};
    other.root.addAndMakeVisible(later);
    check(other.getProperties().handlesTouchEvents, "a subtree joining with one");
};

auto tHostPinch = test("GestureHost/twoFingersPinchWhileTheFirstIsTheMouse") = []
{
    auto harness = HostHarness {};
    auto& host = harness.host;
    auto& pad = host.root.pad;
    auto pinch = PinchGesture {pad};
    auto rotation = RotationGesture {pad};
    auto last = PinchEvent {};
    pinch.onPinch = [&](const PinchEvent& event) { last = event; };

    host.touchBegan(finger(7, {130.f, 150.f}, 1.0, TouchPhase::Began));
    check(pad.downs == 1, "the first finger is the mouse");

    host.touchBegan(finger(8, {170.f, 150.f}, 1.0, TouchPhase::Began));
    check(pad.downs == 1, "the second reaches gestures alone");

    host.touchMoved(finger(7, {110.f, 150.f}, 1.05, TouchPhase::Moved));
    host.touchMoved(finger(8, {190.f, 150.f}, 1.05, TouchPhase::Moved));

    check(pinch.isActive());
    check(!rotation.isActive(), "they did not turn");
    check(isNear(last.scale, 2.f));
    check(isNear(last.centre.x, 50.f), "in the pad's own coordinates");
    check(pad.cancels == 1, "and the pinch took the mouse's press");

    host.touchEnded(finger(8, {190.f, 150.f}, 1.1, TouchPhase::Ended));
    check(last.phase == GesturePhase::ended);

    host.touchEnded(finger(7, {110.f, 150.f}, 1.1, TouchPhase::Ended));
    check(pad.ups == 0);

    host.touchBegan(finger(9, {150.f, 150.f}, 2.0, TouchPhase::Began));
    host.touchEnded(finger(9, {150.f, 150.f}, 2.05, TouchPhase::Ended));
    check(pad.downs == 2 && pad.ups == 1, "a later finger is the mouse again");
};

auto tHostThroughView = test("GestureHost/fingersReachTheHostThroughItsView") = []
{
    auto harness = HostHarness {};
    auto& host = harness.host;
    auto pinch = PinchGesture {host.root.pad};

    host.dispatchTouchEvent(finger(1, {130.f, 150.f}, 1.0, TouchPhase::Began));
    host.dispatchTouchEvent(finger(2, {170.f, 150.f}, 1.0, TouchPhase::Began));
    host.dispatchTouchEvent(finger(2, {200.f, 150.f}, 1.1, TouchPhase::Moved));

    check(pinch.isActive(), "the second finger was not dropped");

    host.dispatchTouchEvent(finger(1, {130.f, 150.f}, 1.2, TouchPhase::Ended));
    host.dispatchTouchEvent(finger(2, {200.f, 150.f}, 1.2, TouchPhase::Ended));
    check(!pinch.isActive());
};

auto tHostTouchCancelled = test("GestureHost/aCancelledTouchCancelsItsGestures") = []
{
    auto harness = HostHarness {};
    auto& host = harness.host;
    auto pan = PanGesture {host.root.pad};
    auto phases = Phases {};
    pan.onPan = [&](const PanEvent& event) { phases.add(event.phase); };

    host.touchBegan(finger(1, {110.f, 110.f}, 1.0, TouchPhase::Began));
    host.touchMoved(finger(1, {140.f, 110.f}, 1.1, TouchPhase::Moved));
    host.touchEnded(finger(1, {140.f, 110.f}, 1.2, TouchPhase::Cancelled));

    check(phases.startsWith(GesturePhase::began));
    check(phases.endsWith(GesturePhase::cancelled));
};

auto tHostScrollPanel =
    test("GestureHost/aListThatScrollsTakesTheFingerFromWhatItHolds") = []
{
    auto host = HostFor<Component> {};
    host.setAnimationClockEnabled(false);
    host.setBounds({0.f, 0.f, 200.f, 300.f});
    host.root.setBounds({0.f, 0.f, 200.f, 300.f});

    auto panel = ScrollPanel {};
    auto content = Component {};
    auto row = Pad {};

    host.root.addAndMakeVisible(panel);
    panel.setBounds({0.f, 0.f, 200.f, 300.f});
    content.setBounds({0.f, 0.f, 200.f, 2000.f});
    content.addAndMakeVisible(row);
    row.setBounds({0.f, 0.f, 200.f, 2000.f});
    panel.setContent(content);

    auto pan = PanGesture {row};
    pan.setMinimumDistance(60.f);
    auto pans = 0;
    pan.onPan = [&](const PanEvent&) { ++pans; };

    host.mouseDown(touchAt({100.f, 200.f}, 0.0));
    host.mouseDragged(touchAt({100.f, 170.f}, 0.05));
    check(panel.getScrollPosition() > 0.f, "the panel scrolls first");

    host.mouseDragged(touchAt({100.f, 100.f}, 0.1));
    host.mouseUp(touchAt({100.f, 100.f}, 0.5));

    check(pans == 0, "and the row's pan never gets the finger back");
};

auto tHostTrackpad =
    test("GestureHost/aTrackpadPinchNobodyConsumedReachesAPinch") = []
{
    using Phase = eacp::Graphics::ScrollPhase;

    auto harness = HostHarness {};
    auto pinch = PinchGesture {harness.host.root.pad};
    auto phases = Phases {};
    pinch.onPinch = [&](const PinchEvent& event) { phases.add(event.phase); };

    auto magnify = [&](Point position, Phase phase, float scale)
    {
        harness.host.mouseMagnify({.pos = position,
                                   .downPos = position,
                                   .type = eacp::Graphics::MouseEventType::Magnify,
                                   .scrollPhase = phase,
                                   .magnifyScale = scale});
    };

    magnify({150.f, 150.f}, Phase::Began, 1.f);
    magnify({300.f, 300.f}, Phase::Changed, 1.2f);
    magnify({300.f, 300.f}, Phase::Ended, 1.f);

    check(phases.seen.size() == 3, "kept the pinch as the pointer left the pad");
    check(isNear(pinch.getScale(), 1.2f));

    magnify({350.f, 350.f}, Phase::Began, 1.f);
    check(phases.seen.size() == 3, "nothing to pinch out there");
};

auto tHostRemoved = test("GestureHost/aComponentRemovedMidPanIsLetGo") = []
{
    auto harness = HostHarness {};
    auto& root = harness.host.root;
    auto pan = PanGesture {root.pad};
    auto calls = 0;
    pan.onPan = [&](const PanEvent&) { ++calls; };

    harness.press({110.f, 110.f});
    harness.drag({140.f, 110.f});
    check(calls == 1);

    root.removeChildComponent(root.pad);

    harness.drag({170.f, 110.f});
    harness.release({170.f, 110.f});

    check(calls == 1, "nothing after it left");
    check(!pan.isActive());
};
} // namespace GestureTests
