#include "Common.h"

#include <NanoTest/NanoTest.h>

#include <algorithm>

// A finger scrolling a panel or a list, and the safe area the root is laid out
// in. Nothing is rendered and no display link runs: every event carries its own
// time and the host's animations are stepped by hand, so a fling is the same
// numbers on every run.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace
{
constexpr auto frame = 1.0 / 60.0;

struct Content final : Component
{
    Content()
    {
        button.onClick = [this] { ++clicks; };
        addAndMakeVisible(button);
        addAndMakeVisible(slider);
    }

    void resized() override
    {
        button.setBounds({0.f, 100.f, getWidth(), 40.f});
        slider.setBounds({0.f, 200.f, getWidth(), 40.f});
    }

    Button button {"Press"};
    Slider slider;
    int clicks = 0;
};

struct PanelHarness
{
    PanelHarness()
    {
        host.setAnimationClockEnabled(false);
        host.setBounds({0.f, 0.f, 200.f, 300.f});
        host.root.setBounds({0.f, 0.f, 200.f, 300.f});

        host.root.addAndMakeVisible(panel);
        panel.setBounds({0.f, 0.f, 200.f, 300.f});

        content.setBounds({0.f, 0.f, 200.f, 2000.f});
        panel.setContent(content);

        content.slider.onDragStart = [this] { ++dragStarts; };
        content.slider.onDragEnd = [this] { ++dragEnds; };
    }

    // A finger dragged from `from` to `to` in `steps` moves `seconds` apart.
    void swipe(Point from, Point to, int steps, double seconds, bool lift = true)
    {
        host.mouseDown(touchAt(from, time));

        for (auto step = 1; step <= steps; ++step)
        {
            auto t = (float) step / (float) steps;
            time += seconds;
            host.mouseDragged(touchAt(
                {from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t}, time));
        }

        if (lift)
            host.mouseUp(touchAt(to, time));
    }

    void tap(Point position)
    {
        host.mouseDown(touchAt(position, time));
        host.mouseUp(touchAt(position, time + 0.05));
        time += 0.1;
    }

    int runFling(int maximumFrames = 2000)
    {
        auto frames = 0;

        while (host.isAnimating() && frames < maximumFrames)
        {
            host.advanceAnimations(frame);
            ++frames;
        }

        return frames;
    }

    HostFor<Component> host;
    ScrollPanel panel;
    Content content;

    double time = 10.0;
    int dragStarts = 0;
    int dragEnds = 0;
};

struct RowModel final : ListBoxModel
{
    int getNumRows() override { return 100; }

    void paintRow(UI::Graphics&, int, const Rect&, bool) override {}

    void selectedRowChanged(int row) override
    {
        lastSelected = row;
        ++selections;
    }

    int lastSelected = -1;
    int selections = 0;
};

struct ListHarness
{
    ListHarness()
    {
        host.setAnimationClockEnabled(false);
        host.setBounds({0.f, 0.f, 200.f, 200.f});
        host.root.setBounds({0.f, 0.f, 200.f, 200.f});

        host.root.addAndMakeVisible(list);
        list.setBounds({0.f, 0.f, 200.f, 200.f});
        list.setRowHeight(20.f);
        list.setModel(&model);
    }

    HostFor<Component> host;
    RowModel model;
    ListBox list;
};

struct FingerHarness
{
    // Five moves in fifty milliseconds, after resting where it landed.
    Point flick(Point travel, double rest = 0.0)
    {
        scroller.press({}, time);
        time += rest;

        for (auto step = 1; step <= 5; ++step)
        {
            auto part = (float) step / 5.f;
            time += 0.01;
            scroller.drag({travel.x * part, travel.y * part}, time);
        }

        scroller.release(travel, time);
        return scroller.getVelocity();
    }

    void coast(double seconds)
    {
        time += seconds;
        scroller.advance(seconds);
    }

    // A press at the origin dragged through `path`, left held.
    Point dragThrough(const Vector<Point>& path)
    {
        auto scrolled = Point {};
        scroller.press({}, time);

        for (auto& position: path)
        {
            time += 0.01;
            scrolled = scrolled + scroller.drag(position, time);
        }

        return scrolled;
    }

    TouchScroller scroller {ScrollAxes::both};
    double time = 10.0;
};

bool isNearSpeed(float speed, float expected)
{
    return std::abs(speed - expected) < 1.f;
}

UI::MouseEvent componentTouchAt(Point position, double time)
{
    auto event = UI::MouseEvent {};
    event.position = position;
    event.timestamp = time;
    event.fromTouch = true;
    return event;
}

const auto flickUp = Point {0.f, -100.f};
constexpr auto flickUpSpeed = 2000.f;

constexpr auto everyEdge =
    OverscrollEdges {.left = true, .top = true, .right = true, .bottom = true};

// A page 1000 points longer than its viewport, scrolled by a TouchScrolling.
struct OverscrollHarness
{
    explicit OverscrollHarness(OverscrollEdges edges = everyEdge,
                               ScrollAxes axes = ScrollAxes::vertical)
        : scrolling(host.root, axes)
    {
        host.setAnimationClockEnabled(false);
        scrolling.setOverscroll(edges, viewport);
    }

    void press(Point position = {})
    {
        finger = position;
        scrolling.press(componentTouchAt(finger, time));
    }

    // A finger down where the last one was, its press() held back.
    void land() { scrolling.catchFling(componentTouchAt(finger, time)); }

    void dragBy(Point travel, double seconds = 0.01)
    {
        time += seconds;
        finger = finger + travel;
        offset = scrolling.drag(componentTouchAt(finger, time), offset, maximum);
    }

    // Uses up the slop, so the drags after it move by all of their travel.
    void grab(Point towards)
    {
        auto direction = towards.normalized();
        auto justPastSlop = touchSlop * 1.001f;

        press();
        dragBy({direction.x * justPastSlop, direction.y * justPastSlop});
    }

    bool release() { return scrolling.release(componentTouchAt(finger, time)); }

    void rest(double seconds = 0.2) { time += seconds; }

    // Held past an end and let go with no speed.
    void letGoAfterPulling(Point travel)
    {
        grab(travel);
        dragBy(travel);
        rest();
        release();
    }

    void flick(Point travel)
    {
        press();

        for (auto step = 0; step < 5; ++step)
            dragBy({travel.x * 0.2f, travel.y * 0.2f});

        release();
    }

    void step(double seconds = frame)
    {
        time += seconds;
        offset = scrolling.advance(seconds, offset, maximum);
    }

    int settle(int maximumFrames = 1000)
    {
        auto frames = 0;

        for (; scrolling.isFlinging() && frames < maximumFrames; ++frames)
            step();

        return frames;
    }

    Point shown() const { return offset + scrolling.getOverscroll(); }
    float past() const { return scrolling.getOverscroll().y; }

    bool offsetInRange() const
    {
        return offset.x >= 0.f && offset.x <= maximum.x && offset.y >= 0.f
               && offset.y <= maximum.y;
    }

    HostFor<Component> host;
    TouchScrolling scrolling;
    Point viewport {200.f, 400.f};
    Point maximum {0.f, 1000.f};
    Point offset;
    Point finger;
    double time = 10.0;
};

bool isWithin(float value, float expected, float tolerance = 0.05f)
{
    return std::abs(value - expected) <= tolerance;
}

const auto pullDown = Point {0.f, 100.f};
const auto pullUp = Point {0.f, -100.f};
} // namespace

auto tSlopIsATap = test("TouchScroll/movementInsideTheSlopIsStillATap") = []
{
    auto harness = PanelHarness {};

    harness.swipe({100.f, 120.f}, {103.f, 114.f}, 3, 0.02);

    check(harness.panel.getScrollPosition() == 0.f, "nothing scrolled");
    check(harness.content.clicks == 1, "and the button was clicked");
    check(!harness.host.isAnimating());
};

auto tDragScrolls =
    test("TouchScroll/aDragPastTheSlopScrollsAndCancelsTheChild") = []
{
    auto harness = PanelHarness {};

    harness.swipe({100.f, 120.f}, {100.f, 20.f}, 10, 0.5, false);

    check(harness.panel.getScrollPosition() == 100.f - touchSlop,
          "the content followed the finger from the edge of the slop");

    harness.host.mouseUp(touchAt({100.f, 20.f}, harness.time + 0.5));

    check(harness.content.clicks == 0, "the button the finger started on is not");
    check(!harness.host.isAnimating(), "a finger held still before lifting");
    check(!harness.panel.isFlinging());
};

auto tFling = test("TouchScroll/aFlingCoastsSlowsAndStops") = []
{
    auto harness = PanelHarness {};

    harness.swipe({100.f, 250.f}, {100.f, 130.f}, 6, 0.01);

    auto released = harness.panel.getScrollPosition();

    check(harness.panel.isFlinging(), "let go moving, the content carries on");
    check(harness.host.isAnimating());

    harness.host.advanceAnimations(frame);
    auto first = harness.panel.getScrollPosition() - released;

    harness.host.advanceAnimations(frame);
    auto second = harness.panel.getScrollPosition() - released - first;

    check(first > 0.f, "in the direction the finger was going");
    check(second < first, "and slower each frame");

    auto frames = harness.runFling();

    check(frames < 2000, "it stops of its own accord");
    check(!harness.panel.isFlinging() && !harness.host.isAnimating());

    // Two seconds' worth of a 2000 point-per-second fling, give or take.
    auto travelled = harness.panel.getScrollPosition() - released;
    check(travelled > 600.f && travelled < 1200.f);
    check(harness.content.clicks == 0);
};

auto tFlingRepeats = test("TouchScroll/theSameFlingScrollsTheSameDistance") = []
{
    auto distance = []
    {
        auto harness = PanelHarness {};
        harness.swipe({100.f, 250.f}, {100.f, 150.f}, 5, 0.01);
        harness.runFling();
        return harness.panel.getScrollPosition();
    };

    check(distance() == distance());
};

auto tFlingEdge = test("TouchScroll/aFlingStopsAtTheEdge") = []
{
    auto harness = PanelHarness {};

    harness.panel.setScrollPosition(1650.f);
    harness.swipe({100.f, 250.f}, {100.f, 100.f}, 5, 0.01);

    auto frames = harness.runFling();

    check(harness.panel.getScrollPosition() == 1700.f, "clamped at the bottom");
    check(frames < 30, "and stopped there rather than pushing against it");
    check(!harness.host.isAnimating());
};

auto tPressStopsFling =
    test("TouchScroll/aPressDuringAFlingStopsItAndClicksNothing") = []
{
    auto harness = PanelHarness {};

    harness.swipe({100.f, 250.f}, {100.f, 130.f}, 6, 0.01);
    harness.host.advanceAnimations(frame);

    check(harness.panel.isFlinging());

    // The button brought under the finger, so the press lands on it: a press
    // on a moving list only stops it, whatever it lands on.
    auto stoppedAt = harness.panel.getScrollPosition();
    harness.content.button.setBounds({0.f, stoppedAt + 100.f, 200.f, 40.f});

    harness.tap({100.f, 120.f});

    check(!harness.panel.isFlinging() && !harness.host.isAnimating());
    check(harness.content.clicks == 0);

    harness.host.advanceAnimations(frame);
    check(harness.panel.getScrollPosition() == stoppedAt, "and it stays stopped");
};

auto tFlicksBuildUp = test("TouchScroll/repeatedFlicksBuildUpSpeed") = []
{
    auto finger = FingerHarness {};
    auto speed = finger.flick(flickUp).y;

    check(isNearSpeed(speed, flickUpSpeed));

    for (auto flicks = 0; flicks < 2; ++flicks)
    {
        finger.coast(0.1);
        auto carried = finger.scroller.getVelocity().y;
        speed = finger.flick(flickUp).y;

        check(isNearSpeed(speed, flickUpSpeed + carried),
              "its own speed and what the caught fling had left");
    }

    check(speed > flickUpSpeed * 2.f);
};

auto tFlicksCapped = test("TouchScroll/speedBuiltUpByFlicksIsCapped") = []
{
    auto finger = FingerHarness {};

    for (auto flicks = 0; flicks < 10; ++flicks)
        finger.flick(flickUp);

    check(isNearSpeed(finger.scroller.getVelocity().y, 8000.f));
};

auto tFlickBack = test("TouchScroll/aFlickTheOtherWayKeepsOnlyItsOwnSpeed") = []
{
    auto finger = FingerHarness {};

    finger.flick(flickUp);

    check(isNearSpeed(finger.flick({0.f, 100.f}).y, -flickUpSpeed));
};

auto tCaughtByTap = test("TouchScroll/aTapOnAFlingLeavesNoSpeedForTheNextFlick") = []
{
    auto finger = FingerHarness {};

    finger.flick(flickUp);
    finger.scroller.press({}, finger.time);

    check(!finger.scroller.isFlinging(), "stopped as the finger lands");

    finger.time += 0.02;

    check(!finger.scroller.release({}, finger.time));
    check(!finger.scroller.isFlinging());
    check(isNearSpeed(finger.flick(flickUp).y, flickUpSpeed));
};

auto tCaughtThenRested =
    test("TouchScroll/aFingerRestingOnACaughtFlingDropsItsSpeed") = []
{
    auto brief = FingerHarness {};
    brief.flick(flickUp);

    check(brief.flick(flickUp, 0.1).y > flickUpSpeed * 1.5f);

    auto rested = FingerHarness {};
    rested.flick(flickUp);

    check(isNearSpeed(rested.flick(flickUp, 0.2).y, flickUpSpeed));
};

auto tCaughtThenDragged =
    test("TouchScroll/aLongDragAfterACaughtFlingDropsItsSpeed") = []
{
    auto finger = FingerHarness {};

    finger.flick(flickUp);
    finger.scroller.press({}, finger.time);

    for (auto step = 1; step <= 60; ++step)
        finger.scroller.drag({0.f, -10.f * (float) step},
                             finger.time + 0.01 * step);

    finger.scroller.release({0.f, -600.f}, finger.time + 0.6);

    check(isNearSpeed(finger.scroller.getVelocity().y, 1000.f));
};

auto tCaughtSlowRelease =
    test("TouchScroll/aSlowReleaseAfterACaughtFlingStaysStopped") = []
{
    auto finger = FingerHarness {};

    finger.flick(flickUp);
    finger.scroller.press({}, finger.time);
    finger.scroller.drag({0.f, -20.f}, finger.time + 0.05);
    finger.scroller.release({0.f, -20.f}, finger.time + 0.3);

    check(!finger.scroller.isFlinging());
};

auto tCaughtAxes = test("TouchScroll/eachAxisBuildsUpSpeedOnItsOwn") = []
{
    auto finger = FingerHarness {};

    finger.flick({-60.f, -100.f});

    auto turned = finger.flick({60.f, -100.f});

    check(isNearSpeed(turned.x, -1200.f), "the other way across");
    check(isNearSpeed(turned.y, flickUpSpeed * 2.f), "the same way down");

    auto straight = finger.flick(flickUp);

    check(straight.x == 0.f, "nothing across from a flick straight down");
    check(isNearSpeed(straight.y, flickUpSpeed * 3.f));
};

auto tLocksVertical = test("TouchScroll/aMostlyVerticalDragMovesOnlyDown") = []
{
    auto finger = FingerHarness {};
    auto scrolled = finger.dragThrough({{-4.f, -10.f}, {-20.f, -50.f}});

    check(scrolled.x == 0.f);
    check(scrolled.y > 50.f - touchSlop && scrolled.y < 50.f);
};

auto tLocksHorizontal = test("TouchScroll/aMostlyHorizontalDragMovesOnlyAcross") = []
{
    auto finger = FingerHarness {};
    auto scrolled = finger.dragThrough({{-10.f, 4.f}, {-50.f, 20.f}});

    check(scrolled.y == 0.f);
    check(scrolled.x > 50.f - touchSlop && scrolled.x < 50.f);
};

auto tLockStartsForwards = test("TouchScroll/aLockedDragNeverStartsBackwards") = []
{
    auto finger = FingerHarness {};
    auto scrolled = finger.dragThrough({{-3.f, -7.5f}});

    check(finger.scroller.isDragging());
    check(scrolled.x == 0.f && scrolled.y > 0.f);
};

auto tDiagonalIsFree = test("TouchScroll/aDiagonalDragMovesBothWays") = []
{
    auto finger = FingerHarness {};
    auto scrolled = finger.dragThrough({{-10.f, -10.f}, {-10.f, -60.f}});

    check(scrolled.x > 0.f, "free though it went on straight down");
    check(scrolled.y > 50.f);

    auto thrown = finger.flick({-100.f, -100.f});
    check(isNearSpeed(thrown.x, 2000.f) && isNearSpeed(thrown.y, 2000.f));
};

auto tLockHolds = test("TouchScroll/aLockedDragThatDriftsStaysOnItsAxis") = []
{
    auto finger = FingerHarness {};
    auto scrolled =
        finger.dragThrough({{0.f, -10.f}, {-40.f, -20.f}, {-90.f, -30.f}});

    check(scrolled.x == 0.f, "the finger ended up going across");
    check(scrolled.y == 30.f - touchSlop);

    check(finger.scroller.release({-90.f, -30.f}, finger.time));
    check(finger.scroller.getVelocity().x == 0.f, "and across it does not fling");
    check(finger.scroller.getVelocity().y > 0.f);

    auto coasted = finger.scroller.advance(frame);
    check(coasted.x == 0.f && coasted.y > 0.f);
};

auto tLockDecidedAfresh = test("TouchScroll/eachGestureLocksAfresh") = []
{
    auto finger = FingerHarness {};

    auto down = finger.flick({-10.f, -100.f});
    check(down.x == 0.f && isNearSpeed(down.y, flickUpSpeed));

    auto across = finger.flick({-100.f, -10.f});
    check(isNearSpeed(across.x, 2000.f));
    check(across.y == 0.f, "nothing left of the fling it caught");

    auto diagonal = finger.flick({-100.f, -100.f});
    check(diagonal.x > 0.f && diagonal.y > 0.f);
};

auto tLockKeepsBuildUp = test("TouchScroll/aLockedFlickBuildsUpOnlyItsAxis") = []
{
    auto finger = FingerHarness {};

    finger.flick({-100.f, -100.f});
    auto locked = finger.flick({-20.f, -100.f});

    check(locked.x == 0.f, "the caught fling's speed across is dropped");
    check(isNearSpeed(locked.y, flickUpSpeed * 2.f));

    auto diagonal = finger.flick({-100.f, -100.f});

    check(isNearSpeed(diagonal.x, 2000.f), "and does not come back");
};

auto tSingleAxisUnlocked = test("TouchScroll/oneAxisTakesASlantedDragAsBefore") = []
{
    auto finger = FingerHarness {};
    finger.scroller.setAxes(ScrollAxes::vertical);

    auto scrolled = finger.dragThrough({{-9.f, -10.f}, {-80.f, -60.f}});

    check(scrolled.x == 0.f);
    check(scrolled.y == 60.f - touchSlop);

    check(finger.scroller.release({-80.f, -60.f}, finger.time));
    check(finger.scroller.getVelocity().x == 0.f);
};

auto tCaughtAheadOfPress =
    test("TouchScroll/aFlingCaughtAheadOfThePressStillAddsItsSpeed") = []
{
    auto finger = FingerHarness {};

    auto land = [&finger]
    {
        finger.scroller.catchFling(finger.time);
        check(!finger.scroller.isFlinging());
    };

    finger.flick(flickUp);
    land();
    check(isNearSpeed(finger.flick(flickUp).y, flickUpSpeed * 2.f));

    land();
    finger.scroller.stop();
    check(isNearSpeed(finger.flick(flickUp).y, flickUpSpeed),
          "but not once the scroll was stopped for good");

    land();
    finger.time += 0.02;
    land();
    check(isNearSpeed(finger.flick(flickUp).y, flickUpSpeed),
          "nor after a landing that never became a press");
};

auto tCaughtByOwner = test("TouchScroll/anOwnerPressingLateKeepsTheCaughtSpeed") = []
{
    auto distanceAfterCatch = [](bool catches)
    {
        auto host = HostFor<Component> {};
        host.setAnimationClockEnabled(false);

        auto scrolling = TouchScrolling {host.root};
        auto offset = 0.f;

        auto flick = [&](double time)
        {
            scrolling.press(componentTouchAt({}, time));

            for (auto step = 1; step <= 5; ++step)
            {
                auto position = Point {0.f, -20.f * (float) step};
                auto event = componentTouchAt(position, time + 0.01 * step);
                offset = scrolling.drag(event, offset);
            }

            scrolling.release(componentTouchAt(flickUp, time + 0.05));
        };

        flick(1.0);

        if (catches)
            scrolling.catchFling(componentTouchAt({}, 1.1));
        else
            scrolling.stop();

        check(!scrolling.isFlinging() && !host.isAnimating());

        flick(1.1);
        check(scrolling.isFlinging() && host.isAnimating());

        return scrolling.advance(frame, offset, 10000.f) - offset;
    };

    auto caught = distanceAfterCatch(true);
    auto stopped = distanceAfterCatch(false);

    check(stopped > 0.f);
    check(std::abs(caught - stopped * 2.f) < 0.1f);
};

auto tOverscrollOff = test("Overscroll/offByDefaultAndChangesNothing") = []
{
    auto page = OverscrollHarness {OverscrollEdges {}};
    auto scroller = TouchScroller {};
    auto expected = 0.f;

    auto follow = [&](Point travel)
    {
        page.dragBy(travel);
        expected += scroller.drag(page.finger, page.time).y;
        expected = std::clamp(expected, 0.f, page.maximum.y);
        check(page.offset.y == expected);
        check(page.past() == 0.f);
    };

    page.press();
    scroller.press(page.finger, page.time);

    for (auto travel: {60.f, 40.f, -30.f, -200.f, -150.f, -80.f})
        follow({0.f, travel});

    page.release();
    scroller.release(page.finger, page.time);
    check(page.scrolling.isFlinging() && scroller.isFlinging());

    while (scroller.isFlinging())
    {
        auto wanted = expected + scroller.advance(frame).y;
        expected = std::clamp(wanted, 0.f, page.maximum.y);

        if (expected != wanted)
            scroller.stopVertically();

        page.step();
        check(page.offset.y == expected && page.past() == 0.f);
        check(page.scrolling.isFlinging() == scroller.isFlinging());
    }

    check(page.offset.y == page.maximum.y, "it reached the end");

    page.letGoAfterPulling(pullUp);
    check(!page.scrolling.isFlinging());
    page.scrolling.cancel();
    check(page.past() == 0.f && !page.host.isAnimating());
};

auto tOverscrollResists =
    test("Overscroll/aDragPastAnEndMeetsGrowingResistance") = []
{
    auto page = OverscrollHarness {};
    page.grab(pullDown);

    auto lastStep = 40.f;

    for (auto pulls = 0; pulls < 200; ++pulls)
    {
        auto before = page.past();
        page.dragBy({0.f, 40.f});
        auto moved = before - page.past();

        check(moved >= 0.f && moved < lastStep);
        check(page.offset.y == 0.f, "the offset stays at the start");
        check(page.past() > -page.viewport.y);
        lastStep = std::max(moved, 0.001f);
    }

    check(page.past() < -page.viewport.y * 0.9f);

    auto end = OverscrollHarness {};
    end.offset = end.maximum;
    end.grab(pullUp);
    end.dragBy(pullUp);

    check(end.offset.y == end.maximum.y);
    check(isWithin(end.past(), 48.4f, 0.1f), "0.55 of the travel, less as it goes");
};

auto tOverscrollDragBack =
    test("Overscroll/draggingBackUndoesItBeforeScrolling") = []
{
    auto page = OverscrollHarness {};
    page.grab(pullDown);
    page.dragBy({0.f, 30.f});
    auto pastAfterThirty = page.past();
    page.dragBy({0.f, 70.f});

    page.dragBy({0.f, -70.f});
    check(isWithin(page.past(), pastAfterThirty), "content and finger in step");
    check(page.offset.y == 0.f);

    page.dragBy({0.f, -29.f});
    check(page.past() < 0.f && page.past() > -1.f && page.offset.y == 0.f);

    page.dragBy({0.f, -21.f});
    check(page.past() == 0.f);
    check(isWithin(page.offset.y, 20.f), "what is left of the travel scrolls");

    page.dragBy({0.f, 1200.f});
    page.dragBy({0.f, -2500.f});
    check(page.offset.y == page.maximum.y && page.past() > 0.f,
          "one move may cross from one end past the other");
};

auto tOverscrollSpring =
    test("Overscroll/lettingGoSpringsBackWithoutOscillating") = []
{
    auto page = OverscrollHarness {};
    page.letGoAfterPulling(pullDown);

    check(page.past() < 0.f, "nothing jumps as the finger lifts");
    check(page.scrolling.isFlinging() && page.host.isAnimating());

    auto frames = 0;

    for (auto last = page.past(); page.scrolling.isFlinging(); ++frames)
    {
        page.step();
        check(page.past() <= 0.f && page.past() >= last);
        check(page.offset.y == 0.f);
        last = page.past();
    }

    check(page.past() == 0.f);
    check(frames > 20 && frames < 90, "over in well under two seconds");

    page.step();
    check(page.past() == 0.f && !page.scrolling.isFlinging());
};

auto tOverscrollStopsHost = test("Overscroll/theHostStopsAnimatingWhenItIsBack") = []
{
    struct Scrolled final : Component
    {
        bool advanceAnimation(double seconds) override
        {
            offset = scrolling.advance(seconds, offset, 100.f);
            return scrolling.isFlinging();
        }

        TouchScrolling scrolling {*this};
        float offset = 0.f;
    };

    auto host = HostFor<Scrolled> {};
    host.setAnimationClockEnabled(false);
    auto& scrolling = host.root.scrolling;

    scrolling.setOverscroll(everyEdge, {200.f, 400.f});
    scrolling.press(componentTouchAt({}, 1.0));
    scrolling.drag(componentTouchAt({0.f, 80.f}, 1.1), 0.f, 100.f);
    check(!host.isAnimating());

    scrolling.release(componentTouchAt({0.f, 80.f}, 1.5));

    auto frames = 0;

    for (; host.isAnimating() && frames < 500; ++frames)
        host.advanceAnimations(frame);

    check(frames > 0 && frames < 90);
    check(scrolling.getOverscroll().y == 0.f && !scrolling.isFlinging());
};

auto tOverscrollReleaseSpeed =
    test("Overscroll/theSpringStartsWithTheFingersSpeed") = []
{
    auto page = OverscrollHarness {};
    page.flick({0.f, 200.f});

    auto released = page.past();
    check(released < 0.f);

    page.step();
    check(page.past() < released, "still going the way it was thrown");

    page.settle();
    check(page.past() == 0.f && page.offset.y == 0.f);

    page.grab(pullDown);
    page.dragBy(pullDown);
    page.rest();

    for (auto step = 0; step < 5; ++step)
        page.dragBy({0.f, -10.f});

    auto before = page.past();
    check(before < 0.f && page.offset.y == 0.f);
    page.release();
    page.step();

    auto unthrown = OverscrollHarness {};
    unthrown.grab(pullDown);
    unthrown.dragBy({0.f, 50.f});
    unthrown.rest();
    unthrown.release();
    check(isWithin(unthrown.past(), before));
    unthrown.step();

    check(page.shown().y > unthrown.shown().y, "thrown back, it returns sooner");
};

auto tOverscrollThrownBack =
    test("Overscroll/thrownBackHardItCarriesOnScrolling") = []
{
    auto page = OverscrollHarness {};
    page.grab(pullDown);
    page.dragBy({0.f, 300.f});
    page.rest();

    for (auto step = 0; step < 5; ++step)
        page.dragBy({0.f, -50.f});

    check(page.past() < 0.f);
    page.release();

    auto last = page.shown().y;
    auto lastMove = 1000.f;

    while (page.scrolling.isFlinging())
    {
        page.step();
        auto moved = page.shown().y - last;
        check(moved >= 0.f && moved < lastMove + 0.01f, "no jump at the end");
        last = page.shown().y;
        lastMove = moved;
    }

    check(page.offset.y > 100.f && page.past() == 0.f);

    auto fixedPage = OverscrollHarness {};
    fixedPage.maximum = {};
    fixedPage.grab(pullDown);
    fixedPage.dragBy({0.f, 300.f});
    fixedPage.rest();

    for (auto step = 0; step < 5; ++step)
        fixedPage.dragBy({0.f, -50.f});

    fixedPage.release();

    while (fixedPage.scrolling.isFlinging())
    {
        fixedPage.step();
        check(fixedPage.past() <= 0.f, "with nowhere to go it stops at its end");
    }

    check(fixedPage.shown().y == 0.f);
};

auto tOverscrollFling =
    test("Overscroll/aFlingPastAnEndOvershootsAndSpringsBack") = []
{
    auto furthestPast = [](float room, Point flicked)
    {
        auto page = OverscrollHarness {};
        page.offset.y = page.maximum.y - room;
        page.flick(flicked);
        check(page.past() == 0.f);

        auto furthest = 0.f;
        auto returning = false;

        while (page.scrolling.isFlinging())
        {
            auto last = page.past();
            page.step();
            furthest = std::max(furthest, page.past());
            returning = returning || page.past() < last;
            check(page.offsetInRange() && page.past() >= 0.f);
            check(!returning || page.past() <= last, "out once and back once");
        }

        check(page.offset.y == page.maximum.y && page.past() == 0.f);
        return furthest;
    };

    auto near = furthestPast(200.f, pullUp);
    auto far = furthestPast(600.f, pullUp);

    check(far > 0.f && near > far, "the faster it arrives, the further it goes");

    // Arriving at 2000 - 108 * 2.002 points a second, over 10e.
    check(isWithin(near, 65.6f, 1.5f));

    auto hardest = furthestPast(700.f, {0.f, -600.f});
    check(hardest > near && hardest <= 100.f, "a quarter of the viewport at most");
};

auto tOverscrollCaught = test("Overscroll/aFingerLandingDuringTheSpringHoldsIt") = []
{
    auto page = OverscrollHarness {};
    page.letGoAfterPulling(pullDown);
    page.step();
    page.step();

    auto caughtAt = page.past();
    page.press();

    check(!page.scrolling.isFlinging() && !page.host.isAnimating());
    page.step();
    check(page.past() == caughtAt, "held where it was");

    page.dragBy({0.f, 4.f});
    check(page.past() == caughtAt, "inside the slop too");

    page.dragBy({0.f, touchSlop - 3.9f});
    check(isWithin(page.past(), caughtAt, 0.1f), "and nothing jumps past it");

    page.dragBy({0.f, 20.f});
    check(page.past() < caughtAt - 2.f);

    page.rest();
    check(!page.release(), "not a tap");
    page.settle();
    check(page.past() == 0.f);

    page.letGoAfterPulling(pullDown);
    page.step();
    page.scrolling.catchFling(componentTouchAt({}, page.time));
    auto held = page.past();
    check(held < 0.f && !page.scrolling.isFlinging());

    check(!page.scrolling.release(componentTouchAt({}, page.time)),
          "a landing that never became a press is not a tap either");
    check(page.past() == held);
    check(page.scrolling.isFlinging() && page.host.isAnimating());
    page.settle();
    check(page.past() == 0.f);
};

auto tTapAfterInterruptedDrag =
    test("TouchScroll/aTapAfterAnInterruptedDragMovesNothing") = []
{
    auto tapAfter = [](void (TouchScrolling::*interrupt)())
    {
        auto page = OverscrollHarness {OverscrollEdges {}};
        page.grab(pullUp);
        page.dragBy(pullUp);
        (page.scrolling.*interrupt)();

        auto offset = page.offset;
        page.rest(0.02);
        page.land();
        page.rest(0.02);

        check(page.release(), "the finger never dragged, so it was a tap");
        check(!page.scrolling.isFlinging() && !page.host.isAnimating());

        page.step();
        check(page.offset == offset);

        page.flick(pullUp);
        page.step();
        auto once = page.scrolling.isFlinging();
        auto before = page.offset;
        page.step();
        check(once && page.offset.y > before.y, "and the next flick still flings");
    };

    tapAfter(&TouchScrolling::stop);
    tapAfter(&TouchScrolling::cancel);
};

auto tStoppedDragContinues =
    test("TouchScroll/aDragInterruptedByAStopContinuesUnderTheFinger") = []
{
    auto page = OverscrollHarness {};
    page.grab(pullUp);
    page.dragBy({0.f, -20.f});
    page.scrolling.stop();

    auto offset = page.offset;
    page.dragBy({0.f, -20.f});
    check(isWithin(page.offset.y, offset.y + 20.f));

    check(!page.release(), "not a tap");
    check(page.scrolling.isFlinging() && page.host.isAnimating());
};

auto tTapOnCancelledBounce =
    test("Overscroll/aTapCatchingACancelledDragsBounceAddsNoSpeed") = []
{
    auto page = OverscrollHarness {};
    page.grab(pullDown);
    page.dragBy(pullDown);
    page.scrolling.cancel();
    page.step();

    page.land();
    auto held = page.past();
    check(held < 0.f && !page.scrolling.isFlinging());

    page.rest(0.02);
    check(!page.release(), "it caught the bounce, so it is not a tap");
    check(page.past() == held);

    page.step();
    check(page.past() > held, "it only springs back");
    page.settle();
    check(page.past() == 0.f && page.offset.y == 0.f);
};

auto tOverscrollCancel = test("Overscroll/aCancelSpringsBackAndAStopDoesNot") = []
{
    auto page = OverscrollHarness {};
    page.grab(pullDown);
    page.dragBy(pullDown);
    auto held = page.past();

    page.scrolling.cancel();
    check(page.past() == held && page.scrolling.isFlinging());
    check(page.host.isAnimating());

    page.step();
    page.scrolling.stop();
    check(page.past() == 0.f && !page.scrolling.isFlinging());
    check(!page.host.isAnimating());

    page.flick(pullUp);
    page.scrolling.cancel();
    check(!page.scrolling.isFlinging() && !page.host.isAnimating(),
          "with nothing past an end, a cancel only stops");
};

auto tOverscrollFrameRate = test("Overscroll/thePathIsTheSameAtAnyFrameRate") = []
{
    auto comparePaths = [](auto start)
    {
        auto coarse = OverscrollHarness {};
        auto fine = OverscrollHarness {};
        auto uneven = OverscrollHarness {};

        for (auto* page: {&coarse, &fine, &uneven})
            start(*page);

        for (auto frames = 0; frames < 240; ++frames)
        {
            coarse.step(frame);
            fine.step(frame * 0.5);
            fine.step(frame * 0.5);
            uneven.step(frame * 0.2);
            uneven.step(frame * 0.8);

            check(isWithin(coarse.shown().y, fine.shown().y, 0.2f));
            check(isWithin(coarse.shown().y, uneven.shown().y, 0.2f));
        }

        check(coarse.past() == 0.f && !coarse.scrolling.isFlinging());
        check(!fine.scrolling.isFlinging() && !uneven.scrolling.isFlinging());
    };

    comparePaths([](OverscrollHarness& page) { page.letGoAfterPulling(pullDown); });

    comparePaths(
        [](OverscrollHarness& page)
        {
            page.offset.y = 733.f;
            page.flick(pullUp);
        });

    comparePaths(
        [](OverscrollHarness& page)
        {
            page.grab(pullDown);
            page.dragBy({0.f, 300.f});
            page.dragBy({0.f, -100.f}, 0.03);
            page.dragBy({0.f, -100.f}, 0.03);
            page.release();
        });
};

auto tOverscrollAxes = test("Overscroll/eachAxisAndEachEndIsItsOwn") = []
{
    auto page = OverscrollHarness {everyEdge, ScrollAxes::both};
    page.maximum = {300.f, 1000.f};

    page.grab({100.f, 100.f});
    page.dragBy({80.f, 40.f});
    check(page.scrolling.getOverscroll().x < page.past() && page.past() < 0.f);

    page.dragBy({-200.f, 0.f});
    check(page.offset.x > 0.f && page.scrolling.getOverscroll().x == 0.f);
    check(page.past() < 0.f && page.offset.y == 0.f);

    page.scrolling.stop();
    page.offset = {};
    page.grab({10.f, 100.f});
    page.dragBy({60.f, 100.f});
    check(page.scrolling.getOverscroll().x == 0.f, "a drag locked to one axis");
    check(page.past() < 0.f);

    page.scrolling.stop();
    page.scrolling.setOverscroll({.bottom = true}, page.viewport);
    page.grab({100.f, 100.f});
    page.dragBy({100.f, 100.f});
    check(page.shown() == Point {}, "neither left nor top gives");

    page.scrolling.stop();
    page.offset = page.maximum;
    page.grab({-100.f, -100.f});
    page.dragBy({-100.f, -100.f});
    check(page.shown().x == page.maximum.x && page.past() > 0.f);

    page.scrolling.setOverscroll({}, page.viewport);
    check(page.past() == 0.f, "an end turned off lets go");

    auto upAndDown = OverscrollEdges::along(ScrollAxes::vertical);
    check(upAndDown.top && upAndDown.bottom && !upAndDown.left && !upAndDown.right);
};

auto tOverscrollRelayout = test("Overscroll/aRelayoutNeitherJumpsNorSticks") = []
{
    for (auto newMaximum: {0.f, 400.f, 1500.f})
    {
        auto springing = OverscrollHarness {};
        springing.offset = springing.maximum;
        springing.letGoAfterPulling(pullUp);

        auto past = springing.past();
        springing.maximum.y = newMaximum;
        springing.step();

        check(springing.offset.y == std::min(1000.f, newMaximum));
        check(springing.past() > 0.f && springing.past() < past);
        check(springing.settle() < 90 && springing.past() == 0.f);
        check(springing.offsetInRange());

        auto held = OverscrollHarness {};
        held.offset = held.maximum;
        held.grab(pullUp);
        held.dragBy(pullUp);
        past = held.past();
        held.maximum.y = newMaximum;
        held.dragBy({0.f, -1.f});

        check(held.offsetInRange());
        check(held.past() >= past && held.past() < past + 1.f);

        held.rest();
        held.release();
        check(held.settle() < 90 && held.past() == 0.f);
    }

    auto rotated = OverscrollHarness {};
    rotated.grab(pullDown);
    rotated.dragBy({0.f, 2000.f});
    rotated.scrolling.setOverscroll(everyEdge, {400.f, 200.f});
    check(rotated.past() < 0.f && rotated.past() > -200.f);

    rotated.rest();
    rotated.release();
    check(rotated.settle() < 90 && rotated.past() == 0.f);
};

auto tPanelBuildsUp =test("TouchScroll/aPanelFlickedAgainGoesFaster") = []
{
    auto harness = PanelHarness {};

    auto flickAndStep = [&harness]
    {
        harness.swipe({100.f, 250.f}, {100.f, 150.f}, 5, 0.01);
        auto released = harness.panel.getScrollPosition();
        harness.host.advanceAnimations(frame);
        return harness.panel.getScrollPosition() - released;
    };

    auto first = flickAndStep();
    auto second = flickAndStep();

    check(second > first * 1.8f);
};

auto tEdgeDropsSpeed = test("TouchScroll/aFlingThatReachedTheEndAddsNoSpeed") = []
{
    auto harness = PanelHarness {};

    harness.panel.setScrollPosition(1650.f);
    harness.swipe({100.f, 250.f}, {100.f, 100.f}, 5, 0.01);
    harness.host.advanceAnimations(frame);

    check(harness.panel.getScrollPosition() == 1700.f);
    check(!harness.panel.isFlinging());

    harness.panel.setScrollPosition(0.f);
    harness.swipe({100.f, 250.f}, {100.f, 150.f}, 5, 0.01);

    auto released = harness.panel.getScrollPosition();
    harness.host.advanceAnimations(frame);
    auto step = harness.panel.getScrollPosition() - released;

    check(step > 0.f && step < flickUpSpeed * (float) frame);

    auto finger = FingerHarness {};
    finger.flick({-60.f, -100.f});
    finger.scroller.catchFling(finger.time);
    finger.scroller.stopVertically();

    auto speed = finger.flick({-60.f, -100.f});

    check(isNearSpeed(speed.x, 2400.f), "the axis with room left keeps its own");
    check(isNearSpeed(speed.y, flickUpSpeed));
};

auto tMouseDrag = test("TouchScroll/aMouseDragDoesNotScroll") = []
{
    auto harness = PanelHarness {};

    harness.host.mouseDown(pointerAt({100.f, 120.f}, 0.0, false));
    harness.host.mouseDragged(pointerAt({100.f, 20.f}, 0.1, false));
    harness.host.mouseUp(pointerAt({100.f, 20.f}, 0.2, false));

    check(harness.panel.getScrollPosition() == 0.f);
    check(!harness.host.isAnimating());
    check(harness.content.clicks == 0, "a press dragged off a button is a cancel");
};

auto tWheel = test("TouchScroll/theWheelStillScrolls") = []
{
    auto harness = PanelHarness {};

    auto wheel = pointerAt({100.f, 120.f}, 0.0, false);
    wheel.delta = {0.f, -2.f};
    harness.host.mouseWheel(wheel);

    check(harness.panel.getScrollPosition() == 80.f, "two lines of forty points");

    harness.swipe({100.f, 250.f}, {100.f, 130.f}, 6, 0.01);
    check(harness.panel.isFlinging());

    harness.host.mouseWheel(wheel);
    check(!harness.panel.isFlinging() && !harness.host.isAnimating(),
          "and the wheel stops a fling");
};

auto tSliderKeepsDrag =
    test("TouchScroll/aSliderDraggedAlongItsTrackKeepsTheDrag") = []
{
    auto harness = PanelHarness {};
    auto& slider = harness.content.slider;

    harness.swipe({20.f, 220.f}, {180.f, 222.f}, 8, 0.02);

    check(harness.panel.getScrollPosition() == 0.f, "across the panel's axis");
    check(slider.getValue() > 0.85f, "the thumb followed the finger");
    check(harness.dragStarts == 1 && harness.dragEnds == 1);
};

auto tSliderCancelled =
    test("TouchScroll/aScrollStartingOnASliderPutsItsValueBack") = []
{
    auto harness = PanelHarness {};
    auto& slider = harness.content.slider;

    slider.setValue(0.25f);

    harness.swipe({150.f, 220.f}, {152.f, 120.f}, 8, 0.05);

    check(harness.panel.getScrollPosition() > 0.f, "the finger scrolled");
    check(slider.getValue() == 0.25f, "the value the press moved is restored");
    check(harness.dragStarts == 1 && harness.dragEnds == 1,
          "and the gesture is closed exactly once");
};

auto tListTouch = test("TouchScroll/aListFollowsTheFingerAndSelectsOnATap") = []
{
    auto harness = ListHarness {};
    auto& host = harness.host;

    host.mouseDown(touchAt({50.f, 150.f}, 1.0));

    check(harness.model.selections == 0, "a finger does not select on the press");

    host.mouseDragged(touchAt({50.f, 100.f}, 1.5));
    host.mouseUp(touchAt({50.f, 100.f}, 2.0));

    check(harness.list.getScrollPosition() == 50.f - touchSlop);
    check(harness.model.selections == 0, "nor on a scroll");

    host.mouseDown(touchAt({50.f, 10.f}, 3.0));
    host.mouseUp(touchAt({50.f, 10.f}, 3.05));

    check(harness.model.selections == 1);
    check(harness.model.lastSelected == 2, "the row under the finger, scrolled");

    host.mouseDown(touchAt({50.f, 190.f}, 4.0));
    for (auto step = 1; step <= 5; ++step)
        host.mouseDragged(
            touchAt({50.f, 190.f - 24.f * (float) step}, 4.0 + 0.01 * step));
    host.mouseUp(touchAt({50.f, 70.f}, 4.05));

    check(harness.list.isFlinging() && host.isAnimating());

    host.advanceAnimations(frame);

    host.mouseDown(touchAt({50.f, 10.f}, 5.0));
    host.mouseUp(touchAt({50.f, 10.f}, 5.05));

    check(!harness.list.isFlinging(), "a press stops the list");
    check(harness.model.selections == 1, "and selects nothing");

    host.mouseDown(pointerAt({50.f, 10.f}, 6.0, false));
    check(harness.model.selections == 2, "a mouse still selects on the press");
    host.mouseUp(pointerAt({50.f, 10.f}, 6.1, false));
};

auto tListInPanel = test("TouchScroll/aListInsideAPanelScrollsItselfFirst") = []
{
    auto harness = PanelHarness {};
    auto model = RowModel {};
    auto list = ListBox {};

    list.setModel(&model);
    list.setRowHeight(20.f);
    harness.content.addAndMakeVisible(list);
    list.setBounds({0.f, 0.f, 200.f, 100.f});

    harness.swipe({100.f, 90.f}, {100.f, 20.f}, 5, 0.5);

    check(list.getScrollPosition() == 70.f - touchSlop, "the list took the finger");
    check(harness.panel.getScrollPosition() == 0.f, "and the panel did not move");
};

auto tSafeAreaInsets = test("SafeArea/theRootIsLaidOutInsideTheInsets") = []
{
    auto host = ComponentHost {};
    auto root = Component {};
    auto button = Button {};
    auto clicks = 0;

    button.onClick = [&clicks] { ++clicks; };
    root.addAndMakeVisible(button);
    button.setBounds({0.f, 0.f, 100.f, 30.f});

    host.setBounds({0.f, 0.f, 400.f, 800.f});
    host.setRootComponent(root);

    check(sameRect(root.getBounds(), {0.f, 0.f, 400.f, 800.f}),
          "a desktop window has no insets");

    host.setSafeAreaInsets({.top = 40.f, .left = 10.f, .bottom = 300.f});

    check(sameRect(root.getBounds(), {10.f, 40.f, 390.f, 460.f}),
          "the status bar, the cutout and the keyboard are left clear");
    check(sameRect(host.getRootBounds(), root.getBounds()));

    // A press is measured from the root's corner, not the view's.
    host.mouseDown(pointerAt({15.f, 45.f}, 0.0, false));
    host.mouseUp(pointerAt({15.f, 45.f}, 0.1, false));

    check(clicks == 1, "a press at the root's corner lands on what is there");

    host.mouseDown(pointerAt({15.f, 15.f}, 0.2, false));
    host.mouseUp(pointerAt({15.f, 15.f}, 0.3, false));

    check(clicks == 1, "and one under the status bar does not");

    // With no window the platform's layout pass never comes, so the resize it
    // would deliver is delivered here.
    host.setBounds({0.f, 0.f, 500.f, 900.f});
    host.resized();

    check(sameRect(root.getBounds(), {10.f, 40.f, 490.f, 560.f}),
          "a resize keeps the insets");
};

auto tSafeAreaOptOut = test("SafeArea/optingOutLaysTheRootOverTheWholeView") = []
{
    auto host = ComponentHost {};
    auto root = Component {};

    host.setBounds({0.f, 0.f, 400.f, 800.f});
    host.setRootComponent(root);
    host.setSafeAreaInsets({.top = 40.f, .bottom = 30.f});

    check(host.getRespectsSafeArea(), "on by default");
    check(sameRect(root.getBounds(), {0.f, 40.f, 400.f, 730.f}));

    host.setRespectsSafeArea(false);

    check(sameRect(root.getBounds(), {0.f, 0.f, 400.f, 800.f}));

    host.setSafeAreaInsets({.top = 60.f});

    check(sameRect(root.getBounds(), {0.f, 0.f, 400.f, 800.f}),
          "and stays there as the insets change");

    host.setRespectsSafeArea(true);

    check(sameRect(root.getBounds(), {0.f, 60.f, 400.f, 740.f}));
};

auto tSafeAreaKeyboard =
    test("SafeArea/aKeyboardCoveringAFocusedEditorScrollsItIntoView") = []
{
    struct Root final : Component
    {
        void resized() override { panel.setBounds(getLocalBounds()); }

        ScrollPanel panel;
    };

    auto host = ComponentHost {};
    auto root = Root {};
    auto content = Component {};
    auto editor = TextEditor {};

    root.addAndMakeVisible(root.panel);
    content.addAndMakeVisible(editor);
    content.setBounds({0.f, 0.f, 400.f, 800.f});
    editor.setBounds({0.f, 700.f, 400.f, 30.f});
    root.panel.setContent(content);

    host.setBounds({0.f, 0.f, 400.f, 800.f});
    host.setRootComponent(root);
    editor.grabKeyboardFocus();

    check(root.panel.getScrollPosition() == 0.f);

    host.setSafeAreaInsets({.bottom = 300.f});

    check(root.panel.getScrollPosition() == 230.f,
          "the editor's bottom edge sits on the keyboard's top");
};

auto tEditorFocusOnTap =
    test("TouchScroll/anEditorIsFocusedByATapAndNotByAScrollStartingOnIt") = []
{
    auto harness = PanelHarness {};
    auto editor = TextEditor {"text"};

    harness.content.addAndMakeVisible(editor);
    editor.setBounds({0.f, 250.f, 200.f, 40.f});

    harness.swipe({100.f, 270.f}, {100.f, 70.f}, 10, 0.5);

    check(harness.panel.getScrollPosition() > 0.f, "the panel scrolled");
    check(!editor.hasKeyboardFocus(), "and the editor was not focused");
    check(!harness.host.getProperties().wantsTextInput, "so no keyboard");

    harness.runFling();
    harness.panel.setScrollPosition(0.f);
    harness.host.mouseDown(touchAt({100.f, 270.f}, harness.time));

    check(!editor.hasKeyboardFocus(), "a finger does not focus on the press");

    harness.host.mouseUp(touchAt({102.f, 268.f}, harness.time + 0.05));

    check(editor.hasKeyboardFocus(), "but a tap focuses on the release");
    check(harness.host.getProperties().wantsTextInput);

    editor.giveAwayKeyboardFocus();
    harness.host.mouseDown(pointerAt({100.f, 270.f}, harness.time + 1.0, false));

    check(editor.hasKeyboardFocus(), "a mouse still focuses on the press");

    harness.host.mouseUp(pointerAt({100.f, 270.f}, harness.time + 1.1, false));
};

auto tScrollOpensNoEditMenu =
    test("TouchScroll/aScrollStartingOnAFocusedEditorOpensNoEditMenu") = []
{
    auto harness = PanelHarness {};
    auto editor = TextEditor {"text"};

    harness.content.addAndMakeVisible(editor);
    editor.setBounds({0.f, 250.f, 200.f, 40.f});

    harness.tap({10.f, 270.f});
    harness.tap({10.f, 270.f});
    check(harness.host.getEditMenu().has_value());

    harness.swipe({100.f, 270.f}, {100.f, 70.f}, 10, 0.1);
    harness.host.advanceAnimations(1.0);

    check(harness.panel.getScrollPosition() > 0.f, "the panel scrolled");
    check(!harness.host.getEditMenu().has_value(), "closing the menu");
    check(!editor.hasSelection(), "and no word was selected");
};

auto tTapClickFocuses =
    test("TouchScroll/aTapWhoseClickFocusesAnEditorLeavesItFocused") = []
{
    auto harness = PanelHarness {};
    auto checkbox = Checkbox {"Edit"};
    auto editor = TextEditor {"text"};

    harness.content.addAndMakeVisible(checkbox);
    harness.content.addAndMakeVisible(editor);
    checkbox.setBounds({0.f, 20.f, 200.f, 30.f});
    editor.setBounds({0.f, 60.f, 200.f, 30.f});

    auto focusEditor = [&editor](bool) { editor.grabKeyboardFocus(); };
    checkbox.onChange = focusEditor;

    harness.tap({20.f, 35.f});

    check(checkbox.isChecked(), "the tap clicked the box");
    check(editor.hasKeyboardFocus(), "and the focus its click gave is kept");
    check(harness.host.getProperties().wantsTextInput);
};

auto tTapStoppingFlingKeepsFocus =
    test("TouchScroll/aTapThatOnlyStopsAFlingMovesNoFocus") = []
{
    auto harness = PanelHarness {};
    auto editor = TextEditor {"text"};

    harness.host.root.setWantsKeyboardFocus(true);
    harness.content.addAndMakeVisible(editor);
    editor.setBounds({0.f, 1900.f, 200.f, 30.f});
    editor.grabKeyboardFocus();

    harness.swipe({100.f, 250.f}, {100.f, 130.f}, 6, 0.01);
    harness.host.advanceAnimations(frame);

    check(harness.panel.isFlinging());

    harness.tap({100.f, 120.f});

    check(!harness.panel.isFlinging());
    check(editor.hasKeyboardFocus(),
          "the panel's focusable parent did not take it from the editor");
};

auto tDestroyedParentStopsChildFling =
    test("TouchScroll/aFlingingChildOfADestroyedParentIsForgotten") = []
{
    auto host = ComponentHost {};
    auto root = Component {};
    auto parent = makeOwned<Component>();
    auto panel = makeOwned<ScrollPanel>();
    auto content = Component {};

    host.setAnimationClockEnabled(false);
    host.setBounds({0.f, 0.f, 200.f, 300.f});
    host.setRootComponent(root);

    root.addAndMakeVisible(*parent);
    parent->setBounds({0.f, 0.f, 200.f, 300.f});
    parent->addAndMakeVisible(*panel);
    panel->setBounds({0.f, 0.f, 200.f, 300.f});
    content.setBounds({0.f, 0.f, 200.f, 2000.f});
    panel->setContent(content);

    host.mouseDown(touchAt({100.f, 250.f}, 1.0));

    for (auto step = 1; step <= 6; ++step)
        host.mouseDragged(
            touchAt({100.f, 250.f - 20.f * (float) step}, 1.0 + 0.01 * step));

    host.mouseUp(touchAt({100.f, 130.f}, 1.06));

    check(panel->isFlinging() && host.isAnimating());

    parent.reset();

    check(!host.isAnimating(), "the parent took its child's fling with it");

    panel.reset();
    host.advanceAnimations(frame);

    check(!host.isAnimating());
};

auto tDestroyedParentDropsChildFocus =
    test("TouchScroll/aDestroyedParentTakesItsChildsPressAndFocusWithIt") = []
{
    auto host = ComponentHost {};
    auto root = Component {};
    auto parent = makeOwned<Component>();
    auto editor = makeOwned<TextEditor>("text");

    host.setBounds({0.f, 0.f, 200.f, 300.f});
    host.setRootComponent(root);

    root.addAndMakeVisible(*parent);
    parent->setBounds({0.f, 0.f, 200.f, 300.f});
    parent->addAndMakeVisible(*editor);
    editor->setBounds({0.f, 0.f, 200.f, 30.f});

    host.mouseDown(pointerAt({20.f, 15.f}, 1.0, false));

    check(editor->hasKeyboardFocus());

    parent.reset();
    editor.reset();

    check(host.getFocusedComponent() == nullptr);

    host.mouseDragged(pointerAt({30.f, 15.f}, 1.1, false));
    host.mouseUp(pointerAt({30.f, 15.f}, 1.2, false));
    host.keyDown(KeyEvent {});

    check(host.getFocusedComponent() == nullptr, "and nothing reached it after");
};
