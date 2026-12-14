#pragma once

#include "../Common.h"

#include <functional>
#include <memory>

namespace eacp::UI
{
class Component;
class GestureArena;

// Where a recognised gesture is: Began once, Changed any number of times, then
// Ended -- or Cancelled, when something else took the input away. A tap is
// over the moment it is recognised and reports Ended alone.
enum class GesturePhase
{
    began,
    changed,
    ended,
    cancelled
};

// One finger, or the mouse, as a gesture is fed it.
//
// `id` is held from press to release and unique among pointers that are down.
// `time` is seconds on any clock, only differences between two pointers
// meaning anything: what velocity and a long press are measured with, never
// read from a clock by the gesture itself, so a sequence fed by hand always
// gives the same answer. `tapCount` is the platform's own click or tap count on
// a press -- 2 on the second tap of a double tap -- so a double tap keeps the
// user's system setting for how quickly it has to follow the first.
struct GesturePointer
{
    int id = 0;
    Point position;
    double time = 0.0;
    int tapCount = 1;
};

// A recogniser watching one component: it is fed the pointers pressed on the
// component or on anything inside it, and turns them into a tap, a long press,
// a pan, a pinch or a rotation (see Gestures.h).
//
// Held as a member of the component it watches, which it registers with in its
// constructor and leaves in its destructor, the way a PathShape is:
//
//   struct Canvas : Component
//   {
//       PanGesture pan {*this};
//       PinchGesture pinch {*this};
//   };
//
// Constructing one makes the component a mouse target (setInterceptsMouseClicks),
// there being no other way for a press to reach it.
//
// Plain C++ with no clock and no platform under it: the ComponentHost feeds it
// from the same mouse and touch events its components get, identically on
// every platform, and a test can feed it by hand. See the UI README, "Gestures",
// for how one shares a press with the component's own mouse handlers.
class Gesture
{
public:
    explicit Gesture(Component& componentToWatch);
    virtual ~Gesture();

    Gesture(const Gesture&) = delete;
    Gesture& operator=(const Gesture&) = delete;

    Component& getComponent() const;

    // A disabled gesture ignores every press from the next one on; one that is
    // running when disabled is cancelled.
    void setEnabled(bool shouldBeEnabled);
    bool isEnabled() const;

    // Asked the moment the gesture would be recognised, with its own getters
    // already describing it: false and it sits the rest of the press out. What
    // keeps a horizontal pan from taking the vertical drags of a list around it.
    std::function<bool()> shouldBegin = [] { return true; };

    // Recognised and not yet over.
    bool isActive() const;

    // How many pointers it is following now.
    int getPointerCount() const;
    bool isFollowing(int pointerId) const;

    // Whether this gesture and `other`, on the same component, may both be
    // recognised for one press: by default a pan, a pinch and a rotation can,
    // so two fingers can move, zoom and turn a canvas at once, and every other
    // pair excludes the other. Gestures on different components always do,
    // whatever this answers.
    virtual bool runsAlongside(const Gesture& other) const;

    // What feeds a gesture, positions in its component's coordinates. The host
    // calls these; a test may. A pointer it is not following is ignored.
    void pointerDown(const GesturePointer& pointer);
    void pointerMoved(const GesturePointer& pointer);
    void pointerUp(const GesturePointer& pointer);

    // Something else took the press. A recognised gesture reports Cancelled; a
    // possible one gives up. Either way it ignores the pointers it still
    // follows until they lift.
    void cancel();

    // Time passing with nothing moving -- what a long press is waiting for.
    // `time` is on the pointers' clock.
    void advanceTime(double time);

    // Whether advanceTime could recognise something: the host only ticks a
    // clock while some gesture is waiting.
    virtual bool isWaitingForTime() const;

protected:
    // A pointer as a gesture follows it, in its component's coordinates.
    struct Tracked
    {
        int id = 0;
        Point downPosition;
        Point position;
        Point previousPosition;
        double downTime = 0.0;
        double time = 0.0;
        int tapCount = 1;
    };

    const Vector<Tracked>& getPointers() const;

    // Every pointer but `excluded`'s, averaged: the centre a pan or a pinch is
    // measured around.
    Point centreOfPointers(int excluded) const;

    // What a recogniser implements. `pointer` is already updated on a move and
    // still listed on a release. Called only while the gesture is possible or
    // active, never after it has failed or finished.
    virtual void pressed(const Tracked& pointer);
    virtual void moved(const Tracked& pointer);
    virtual void released(const Tracked& pointer);
    virtual void timePassed(double time);

    // A recognised gesture was cancelled: report the Cancelled phase.
    virtual void cancelled();

    // The press is over, every pointer up: clear whatever was measured.
    virtual void reset();

    // Asks to be recognised: shouldBegin, then the host. True means the
    // gesture is now active; false that it failed and sits the press out.
    bool recognise();

    // Not this gesture after all: it ignores the rest of the press.
    void fail();

    // A recognised gesture ended. The pointers still down are ignored.
    void finish();

    bool isPossible() const;

private:
    friend class GestureArena;

    enum class State
    {
        idle,
        possible,
        active,
        done,
        failed
    };

    // A pan, a pinch or a rotation: what runsAlongside pairs by default.
    virtual bool movesContinuously() const;

    Tracked* find(int pointerId);
    void forgetPointer(int pointerId);
    bool isLive(const std::weak_ptr<bool>& token) const;

    Component& component;
    GestureArena* arena = nullptr;
    Vector<Tracked> pointers;
    State state = State::idle;
    bool enabled = true;

    // Released first in the destructor, so a gesture can tell, after calling
    // out to a callback, that the callback destroyed it.
    std::shared_ptr<bool> lifetime = std::make_shared<bool>(true);
};

// Settles which gestures a press belongs to. One per ComponentHost, fed in the
// root's coordinates, and usable alone, which is how the tests drive it.
//
// Each pointer is offered, as it goes down, to the gestures of the component it
// landed on and of every ancestor of it. They all follow it until one is
// recognised, which wins the press: every gesture that cannot run alongside it
// (Gesture::runsAlongside) is cancelled, and none of those is recognised until
// every pointer has lifted. Nearest first, so a pan on a card inside a pannable
// board is the card's.
class GestureArena
{
public:
    GestureArena() = default;
    ~GestureArena();

    GestureArena(const GestureArena&) = delete;
    GestureArena& operator=(const GestureArena&) = delete;

    // `candidates` nearest component first. A pointer still down with the same
    // id is cancelled first.
    void pointerDown(const GesturePointer& pointer,
                     const Vector<Gesture*>& candidates);
    void pointerMoved(const GesturePointer& pointer);
    void pointerUp(const GesturePointer& pointer);
    void pointerCancelled(int pointerId);

    void advanceTime(double time);
    bool isWaitingForTime() const;

    // Whether any pointer is down, and whether one with this id is.
    bool hasPointers() const;
    bool hasPointer(int pointerId) const;

    // Every gesture of every component inside `subtree`, `subtree` itself
    // excluded, loses the press: what a list taking a finger as a scroll does to
    // the gestures of what it holds.
    void cancelInside(const Component& subtree);

    // Drops a gesture without telling it anything: it is being destroyed, or
    // its component has left the tree.
    void forget(Gesture& gesture);
    void forgetWithin(const Component& subtree);

    // Asked before a gesture is recognised, after its own shouldBegin; false
    // makes it fail. The host vetoes an ancestor's gesture here when the
    // pressed component claims the drag for itself (Component::claimsTouchDrag).
    std::function<bool(Gesture&)> allowsRecognition = [](Gesture&) { return true; };

    // A gesture was recognised and won the press.
    std::function<void(Gesture&)> recognised = [](Gesture&) {};

private:
    friend class Gesture;

    struct Pointer
    {
        int id = 0;
        Vector<Gesture*> gestures;
    };

    bool requestRecognition(Gesture& gesture);
    bool takesPart(const Gesture* gesture) const;
    bool canRunTogether(const Gesture& a, const Gesture& b) const;
    void join(Gesture& gesture);
    void endSequenceIfIdle();

    template <typename Deliver>
    void deliver(int pointerId, Deliver&& toEach);

    Pointer* findPointer(int pointerId);
    void removePointer(int pointerId);

    Vector<Pointer> pointers;
    Vector<Gesture*> sequence;
};
} // namespace eacp::UI
