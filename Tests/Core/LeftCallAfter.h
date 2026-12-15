#pragma once

#include <eacp/Core/Core.h>

#include <memory>

// A callAfter scheduled inside Apps::run, and whether it fires once run() has
// returned. On a loaded machine run() can take longer to return than any
// delay, and a callAfter due by then fires inside it, never left pending, so
// only a firing after run() counts. The delay keeps that rare, and the later
// loop lasts until past the time the callAfter was due, however long run()
// took.
class LeftCallAfter
{
public:
    void schedule()
    {
        dueBy = eacp::Time::Deadline {delay + laterLoopMargin};

        auto record = [stateToUse = state]
        {
            if (stateToUse->runReturned)
                stateToUse->firedAfterRun = true;
        };

        eacp::Threads::callAfter(delay, record);
    }

    bool firesInALaterLoop()
    {
        state->runReturned = true;
        eacp::Threads::runEventLoopFor(dueBy.remaining());
        return state->firedAfterRun;
    }

private:
    struct State
    {
        bool runReturned = false;
        bool firedAfterRun = false;
    };

    static constexpr auto delay = eacp::Time::MS {250};
    static constexpr auto laterLoopMargin = eacp::Time::MS {200};

    std::shared_ptr<State> state = std::make_shared<State>();
    eacp::Time::Deadline dueBy {eacp::Time::MS {0}};
};
