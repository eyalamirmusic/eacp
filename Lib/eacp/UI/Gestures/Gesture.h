#pragma once

#include "../Common.h"

#include <functional>
#include <memory>

namespace eacp::UI
{
class Component;
class GestureArena;

// Began once, Changed any number of times, then Ended or Cancelled. A tap
// reports Ended alone.
enum class GesturePhase
{
    began,
    changed,
    ended,
    cancelled
};

// `id` is unique among pointers that are down. `time` is seconds on any clock
// shared by every pointer. `tapCount` is the platform's click or tap count.
struct GesturePointer
{
    int id = 0;
    Point position;
    double time = 0.0;
    int tapCount = 1;
};

// A recogniser held as a member of the component it watches, fed the presses on
// it and its descendants; see the README's "Gestures". Constructing one makes
// the component intercept mouse clicks.
class Gesture
{
public:
    explicit Gesture(Component& componentToWatch);
    virtual ~Gesture();

    Gesture(const Gesture&) = delete;
    Gesture& operator=(const Gesture&) = delete;

    Component& getComponent() const;

    // Disabling cancels a running gesture and ignores presses from the next on.
    void setEnabled(bool shouldBeEnabled);
    bool isEnabled() const;

    // Off by default; on, a host never offers it a press of the mouse.
    void setTouchOnly(bool shouldTakeOnlyTouches);
    bool isTouchOnly() const;

    // Asked as the gesture would be recognised, its getters already describing
    // it; false sits out the rest of the press.
    std::function<bool()> shouldBegin = [] { return true; };

    // Recognised and not yet over.
    bool isActive() const;

    int getPointerCount() const;
    bool isFollowing(int pointerId) const;

    // Whether both may be recognised for one press on the same component; by
    // default a pan, a pinch and a rotation may.
    virtual bool runsAlongside(const Gesture& other) const;

    // Called by the host, in the component's coordinates. A pointer it is not
    // following is ignored.
    void pointerDown(const GesturePointer& pointer);
    void pointerMoved(const GesturePointer& pointer);
    void pointerUp(const GesturePointer& pointer);

    // A recognised gesture reports Cancelled; either way the pointers still down
    // are ignored until they lift.
    void cancel();

    // `time` is on the pointers' clock.
    void advanceTime(double time);

    virtual bool isWaitingForTime() const;

protected:
    // In the component's coordinates.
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

    Point centreOfPointers(int excluded) const;

    // Called only while possible or active. `pointer` is already updated on a
    // move and still listed on a release.
    virtual void pressed(const Tracked& pointer);
    virtual void moved(const Tracked& pointer);
    virtual void released(const Tracked& pointer);
    virtual void timePassed(double time);

    virtual void cancelled();

    // Every pointer is up.
    virtual void reset();

    // Returns whether the gesture is now active; false means it failed.
    bool recognise();

    void fail();

    // The pointers still down are ignored.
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

    virtual bool movesContinuously() const;

    Tracked* find(int pointerId);
    void forgetPointer(int pointerId);
    bool isLive(const std::weak_ptr<bool>& token) const;

    Component& component;
    GestureArena* arena = nullptr;
    Vector<Tracked> pointers;
    State state = State::idle;
    bool enabled = true;
    bool touchOnly = false;

    std::shared_ptr<bool> lifetime = std::make_shared<bool>(true);
};

// Settles which gestures a press belongs to: one per ComponentHost, in root
// coordinates, or alone in a test.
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

    bool hasPointers() const;
    bool hasPointer(int pointerId) const;

    // Every gesture strictly inside `subtree` loses the press.
    void cancelInside(const Component& subtree);

    // Drops gestures without telling them.
    void forget(Gesture& gesture);
    void forgetWithin(const Component& subtree);

    // Asked after the gesture's own shouldBegin; false makes it fail.
    std::function<bool(Gesture&)> allowsRecognition = [](Gesture&) { return true; };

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
