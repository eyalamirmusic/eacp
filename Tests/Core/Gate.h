#pragma once

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Time.h>

// Every blocking wait in the thread tests gives up after this, so a bug fails
// rather than hangs; a passing run never waits on it.
inline constexpr auto threadTestBound = eacp::Time::MS {30000};

// One-shot latch for the thread tests.
class Gate
{
public:
    void open()
    {
        {
            auto lock = eacp::Threads::ScopedLock(mutex);
            isOpen = true;
        }

        opened.notifyAll();
    }

    bool wait()
    {
        auto lock = eacp::Threads::ScopedLock(mutex);
        return opened.waitFor(lock, threadTestBound, [this] { return isOpen; });
    }

private:
    eacp::Threads::Mutex mutex;
    eacp::Threads::ConditionVariable opened;
    bool isOpen = false;
};
