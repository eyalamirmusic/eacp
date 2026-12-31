#pragma once

#include "RemoteViewMessages.h"

#include <eacp/Core/Utils/Containers.h>

#include <functional>
#include <optional>
#include <string>
#include <variant>

namespace eacp::UI
{
using RemoteInput = std::variant<RemoteViewProtocol::Pointer,
                                 RemoteViewProtocol::Key,
                                 RemoteViewProtocol::Focus,
                                 RemoteViewProtocol::TabInto>;

// What a RemoteView holds back while its child has input left to answer.
// Neighbouring moves, drags and wheel steps merge while they wait.
class RemoteInputQueue
{
public:
    static constexpr auto mostUnanswered = 16;
    static constexpr auto mostWaiting = 256;

    // Must not block, nor call back into the queue.
    explicit RemoteInputQueue(std::function<void(std::string)> sendMessage);

    // False, and the input is not taken, when the queue is full.
    [[nodiscard]] bool add(RemoteInput input);

    // The input this answers, if the child was asked it and had not answered.
    std::optional<RemoteInput> answered(std::uint64_t sequence);

    // Nothing waiting and nothing unanswered.
    bool isSettled() const;

private:
    void sendWaiting();

    std::function<void(std::string)> send;
    Vector<RemoteInput> waiting;
    Vector<RemoteInput> unanswered;
    std::uint64_t lastSequence = 0;
};
} // namespace eacp::UI
