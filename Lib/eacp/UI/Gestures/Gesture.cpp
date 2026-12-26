#include "Gesture.h"

#include "../Component/Component.h"

namespace eacp::UI
{
namespace
{
bool gestureComponentIsWithin(const Component* component, const Component& subtree)
{
    for (; component != nullptr; component = component->getParentComponent())
        if (component == &subtree)
            return true;

    return false;
}

GesturePointer inComponentSpace(const GesturePointer& pointer,
                                const Gesture& gesture)
{
    auto local = pointer;
    local.position = gesture.getComponent().rootPointToLocal(pointer.position);
    return local;
}
} // namespace

Gesture::Gesture(Component& componentToWatch)
    : component(componentToWatch)
{
    component.setInterceptsMouseClicks(true);
    component.addGesture(*this);
}

Gesture::~Gesture()
{
    lifetime.reset();

    if (arena != nullptr)
        arena->forget(*this);

    component.removeGesture(*this);
}

Component& Gesture::getComponent() const
{
    return component;
}

void Gesture::setEnabled(bool shouldBeEnabled)
{
    enabled = shouldBeEnabled;

    if (!enabled)
        cancel();
}

bool Gesture::isEnabled() const
{
    return enabled;
}

void Gesture::setTouchOnly(bool shouldTakeOnlyTouches)
{
    touchOnly = shouldTakeOnlyTouches;
}

bool Gesture::isTouchOnly() const
{
    return touchOnly;
}

bool Gesture::isActive() const
{
    return state == State::active;
}

bool Gesture::isPossible() const
{
    return state == State::possible;
}

int Gesture::getPointerCount() const
{
    return (int) pointers.size();
}

bool Gesture::isFollowing(int pointerId) const
{
    return pointers.findIf([&](const Tracked& p) { return p.id == pointerId; })
           != nullptr;
}

bool Gesture::runsAlongside(const Gesture& other) const
{
    return movesContinuously() && other.movesContinuously();
}

bool Gesture::movesContinuously() const
{
    return false;
}

const Vector<Gesture::Tracked>& Gesture::getPointers() const
{
    return pointers;
}

Point Gesture::centreOfPointers(int excluded) const
{
    auto sum = Point {};
    auto count = 0;

    for (auto& pointer: pointers)
    {
        if (pointer.id == excluded)
            continue;

        sum = sum + pointer.position;
        ++count;
    }

    if (count == 0)
        return sum;

    return {sum.x / (float) count, sum.y / (float) count};
}

Gesture::Tracked* Gesture::find(int pointerId)
{
    return pointers.findIf([&](const Tracked& p) { return p.id == pointerId; });
}

void Gesture::forgetPointer(int pointerId)
{
    pointers.removeIndexesMatching([&](const Tracked& p)
                                   { return p.id == pointerId; });

    if (pointers.empty())
        state = State::idle;
}

bool Gesture::isLive(const std::weak_ptr<bool>& token) const
{
    return !token.expired();
}

void Gesture::pointerDown(const GesturePointer& pointer)
{
    if (!enabled || find(pointer.id) != nullptr)
        return;

    if (state == State::idle)
    {
        state = State::possible;
        reset();
    }

    pointers.add({.id = pointer.id,
                  .downPosition = pointer.position,
                  .position = pointer.position,
                  .previousPosition = pointer.position,
                  .downTime = pointer.time,
                  .time = pointer.time,
                  .tapCount = pointer.tapCount});

    if (state == State::possible || state == State::active)
        pressed(pointers.back());
}

void Gesture::pointerMoved(const GesturePointer& pointer)
{
    auto* tracked = find(pointer.id);

    if (tracked == nullptr)
        return;

    tracked->previousPosition = tracked->position;
    tracked->position = pointer.position;
    tracked->time = pointer.time;

    if (state == State::possible || state == State::active)
        moved(*tracked);
}

void Gesture::pointerUp(const GesturePointer& pointer)
{
    auto* tracked = find(pointer.id);

    if (tracked == nullptr)
        return;

    tracked->previousPosition = tracked->position;
    tracked->position = pointer.position;
    tracked->time = pointer.time;

    if (state == State::possible || state == State::active)
    {
        auto token = std::weak_ptr<bool> {lifetime};
        released(*tracked);

        if (!isLive(token))
            return;
    }

    forgetPointer(pointer.id);
}

void Gesture::cancel()
{
    if (state == State::active)
    {
        state = State::failed;
        cancelled();
    }
    else if (state == State::possible)
    {
        state = State::failed;
    }
}

void Gesture::advanceTime(double time)
{
    if (state == State::possible || state == State::active)
        timePassed(time);
}

bool Gesture::isWaitingForTime() const
{
    return false;
}

void Gesture::pressed(const Tracked&) {}
void Gesture::moved(const Tracked&) {}
void Gesture::released(const Tracked&) {}
void Gesture::timePassed(double) {}
void Gesture::cancelled() {}
void Gesture::reset() {}

bool Gesture::recognise()
{
    if (state != State::possible)
        return state == State::active;

    auto token = std::weak_ptr<bool> {lifetime};
    auto allowed = shouldBegin();

    if (!isLive(token))
        return false;

    if (allowed && arena != nullptr)
        allowed = arena->requestRecognition(*this);

    if (!isLive(token))
        return false;

    if (!allowed)
    {
        fail();
        return false;
    }

    state = State::active;

    if (arena != nullptr)
        arena->recognised(*this);

    return isLive(token) && state == State::active;
}

void Gesture::fail()
{
    if (state == State::possible || state == State::active)
        state = State::failed;
}

void Gesture::finish()
{
    if (state == State::active)
        state = State::done;
}

GestureArena::~GestureArena()
{
    for (auto* gesture: sequence)
        gesture->arena = nullptr;
}

GestureArena::Pointer* GestureArena::findPointer(int pointerId)
{
    return pointers.findIf([&](const Pointer& p) { return p.id == pointerId; });
}

void GestureArena::removePointer(int pointerId)
{
    pointers.removeIndexesMatching([&](const Pointer& p)
                                   { return p.id == pointerId; });
}

bool GestureArena::takesPart(const Gesture* gesture) const
{
    return sequence.contains(const_cast<Gesture*>(gesture));
}

void GestureArena::join(Gesture& gesture)
{
    if (sequence.addIfNotThere(&gesture))
        gesture.arena = this;
}

template <typename Deliver>
void GestureArena::deliver(int pointerId, Deliver&& toEach)
{
    auto* entry = findPointer(pointerId);

    if (entry == nullptr)
        return;

    auto gesturesBeforeCallbacks = entry->gestures;

    for (auto* gesture: gesturesBeforeCallbacks)
        if (takesPart(gesture))
            toEach(*gesture);
}

void GestureArena::pointerDown(const GesturePointer& pointer,
                               const Vector<Gesture*>& candidates)
{
    if (hasPointer(pointer.id))
        pointerCancelled(pointer.id);

    auto entry = Pointer {pointer.id, {}};

    for (auto* gesture: candidates)
    {
        if (!gesture->isEnabled())
            continue;

        entry.gestures.add(gesture);
        join(*gesture);
    }

    pointers.add(entry);

    deliver(pointer.id,
            [&](Gesture& gesture)
            { gesture.pointerDown(inComponentSpace(pointer, gesture)); });
}

void GestureArena::pointerMoved(const GesturePointer& pointer)
{
    deliver(pointer.id,
            [&](Gesture& gesture)
            { gesture.pointerMoved(inComponentSpace(pointer, gesture)); });
}

void GestureArena::pointerUp(const GesturePointer& pointer)
{
    deliver(pointer.id,
            [&](Gesture& gesture)
            { gesture.pointerUp(inComponentSpace(pointer, gesture)); });

    removePointer(pointer.id);
    endSequenceIfIdle();
}

void GestureArena::pointerCancelled(int pointerId)
{
    deliver(pointerId,
            [&](Gesture& gesture)
            {
                if (!gesture.isFollowing(pointerId))
                    return;

                gesture.cancel();

                if (takesPart(&gesture))
                    gesture.forgetPointer(pointerId);
            });

    removePointer(pointerId);
    endSequenceIfIdle();
}

void GestureArena::advanceTime(double time)
{
    auto gestures = sequence;

    for (auto* gesture: gestures)
        if (takesPart(gesture))
            gesture->advanceTime(time);
}

bool GestureArena::isWaitingForTime() const
{
    for (auto* gesture: sequence)
        if (gesture->isWaitingForTime())
            return true;

    return false;
}

bool GestureArena::hasPointers() const
{
    return !pointers.empty();
}

bool GestureArena::hasPointer(int pointerId) const
{
    return pointers.findIf([&](const Pointer& p) { return p.id == pointerId; })
           != nullptr;
}

bool GestureArena::canRunTogether(const Gesture& a, const Gesture& b) const
{
    return &a.getComponent() == &b.getComponent() && a.runsAlongside(b)
           && b.runsAlongside(a);
}

bool GestureArena::requestRecognition(Gesture& gesture)
{
    for (auto* other: sequence)
        if (other != &gesture && other->isActive()
            && !canRunTogether(gesture, *other))
            return false;

    if (!allowsRecognition(gesture))
        return false;

    auto others = sequence;

    for (auto* other: others)
        if (other != &gesture && takesPart(other)
            && !canRunTogether(gesture, *other))
            other->cancel();

    return true;
}

void GestureArena::cancelInside(const Component& subtree)
{
    auto gestures = sequence;

    for (auto* gesture: gestures)
    {
        auto* component = &gesture->getComponent();

        if (takesPart(gesture) && component != &subtree
            && gestureComponentIsWithin(component, subtree))
            gesture->cancel();
    }
}

void GestureArena::forget(Gesture& gesture)
{
    sequence.removeAllMatches(&gesture);

    for (auto& pointer: pointers)
        pointer.gestures.removeAllMatches(&gesture);

    gesture.arena = nullptr;
    gesture.pointers.clear();
    gesture.state = Gesture::State::idle;
}

void GestureArena::forgetWithin(const Component& subtree)
{
    auto gestures = sequence;

    for (auto* gesture: gestures)
        if (gestureComponentIsWithin(&gesture->getComponent(), subtree))
            forget(*gesture);
}

void GestureArena::endSequenceIfIdle()
{
    if (!pointers.empty())
        return;

    for (auto* gesture: sequence)
    {
        gesture->arena = nullptr;
        gesture->pointers.clear();
        gesture->state = Gesture::State::idle;
    }

    sequence.clear();
}
} // namespace eacp::UI
