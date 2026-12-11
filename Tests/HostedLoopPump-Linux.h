#pragma once

#include <eacp/Core/Threads/EventLoop-Linux.h>
#include <eacp/Core/Utils/Time.h>

#include <algorithm>
#include <limits>
#include <poll.h>

// Everything a VST3 or CLAP host offers a plugin: one descriptor to wait on and
// one call to make when it fires. Never touches runEventLoop, which a hosted
// copy never runs: runEventLoopUntil cannot stand in for it.
struct HostedLoopPump
{
    template <typename Predicate>
    bool pumpUntil(Predicate ready, eacp::Time::MS timeoutToUse)
    {
        auto deadline = eacp::Time::Deadline {timeoutToUse};

        while (!ready())
        {
            if (deadline.expired())
                return ready();

            const auto wait = std::min(deadline.remaining().count, slice.count);

            auto fds = pollfd {eacp::Threads::getEventLoopFd(), POLLIN, 0};
            ::poll(&fds, 1, (int) wait);

            eacp::Threads::pumpEventLoop();
            ++pumps;
        }

        return true;
    }

    template <typename Predicate>
    bool pumpUntil(Predicate ready)
    {
        return pumpUntil(ready, timeout);
    }

    void pumpFor(eacp::Time::MS howLong)
    {
        pumpUntil([] { return false; }, howLong);
    }

    eacp::Time::MS timeout {5000};

    // The longest one poll waits before the predicate is asked again, for a
    // state that can change with no event of eacp's behind it.
    eacp::Time::MS slice {std::numeric_limits<int>::max()};

    int pumps = 0;
};
