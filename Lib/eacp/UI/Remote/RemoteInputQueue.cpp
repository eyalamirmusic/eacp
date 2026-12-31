#include "RemoteInputQueue.h"

#include <algorithm>
#include <utility>

namespace eacp::UI
{
namespace
{
using QueuedPointer = RemoteViewProtocol::Pointer;

bool canMergePointers(const QueuedPointer& earlier, const QueuedPointer& later)
{
    using Kind = RemoteViewProtocol::PointerKind;
    using Phase = eacp::Graphics::ScrollPhase;

    if (earlier.kind != later.kind || earlier.button != later.button
        || earlier.modifiers != later.modifiers
        || earlier.scrollPhase != later.scrollPhase
        || earlier.preciseWheel != later.preciseWheel)
        return false;

    const auto isStep = later.scrollPhase == Phase::None
                        || later.scrollPhase == Phase::Changed
                        || later.scrollPhase == Phase::Momentum;

    switch (later.kind)
    {
        case Kind::Moved:
        case Kind::Dragged:
            return true;
        case Kind::Wheel:
        case Kind::Magnify:
            return isStep;
        case Kind::Down:
        case Kind::Up:
        case Kind::Exited:
        case Kind::Cancelled:
            return false;
    }

    return false;
}

bool mergePointerInto(RemoteInput& earlierInput, const RemoteInput& laterInput)
{
    auto* earlier = std::get_if<QueuedPointer>(&earlierInput);
    const auto* later = std::get_if<QueuedPointer>(&laterInput);

    if (earlier == nullptr || later == nullptr
        || !canMergePointers(*earlier, *later))
        return false;

    auto merged = *later;
    merged.deltaX += earlier->deltaX;
    merged.deltaY += earlier->deltaY;
    merged.rawDeltaX += earlier->rawDeltaX;
    merged.rawDeltaY += earlier->rawDeltaY;
    merged.magnifyScale *= earlier->magnifyScale;

    *earlier = merged;
    return true;
}

std::uint64_t sequenceOf(const RemoteInput& input)
{
    return std::visit([](const auto& message) { return message.sequence; }, input);
}
} // namespace

RemoteInputQueue::RemoteInputQueue(std::function<void(std::string)> sendMessage)
    : send(std::move(sendMessage))
{
}

bool RemoteInputQueue::add(RemoteInput input)
{
    if (!waiting.empty() && mergePointerInto(waiting.back(), input))
        return true;

    if (waiting.size() >= mostWaiting)
        return false;

    waiting.add(std::move(input));
    sendWaiting();
    return true;
}

std::optional<RemoteInput> RemoteInputQueue::answered(std::uint64_t sequence)
{
    const auto found = std::ranges::find(unanswered, sequence, sequenceOf);

    if (found == unanswered.end())
        return {};

    auto input = std::optional<RemoteInput> {std::move(*found)};
    unanswered.erase(found);
    sendWaiting();
    return input;
}

bool RemoteInputQueue::isSettled() const
{
    return waiting.empty() && unanswered.empty();
}

void RemoteInputQueue::sendWaiting()
{
    while (!waiting.empty() && unanswered.size() < mostUnanswered)
    {
        auto next = std::move(waiting.front());
        waiting.erase(waiting.begin());

        std::visit(
            [this](auto& message)
            {
                message.sequence = ++lastSequence;
                send(RemoteViewProtocol::encode(message));
            },
            next);

        unanswered.add(std::move(next));
    }
}
} // namespace eacp::UI
