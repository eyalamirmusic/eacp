#pragma once

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Time.h>

namespace eacp::Testing
{
// Every blocking wait in the tests gives up after this, so a bug fails rather
// than hangs; a passing run never waits on it.
inline constexpr auto threadTestBound = eacp::Time::MS {30000};

// One-shot latch. It opens as it is destroyed, so a test that fails before
// opening it never leaves a thread blocked in wait() until the bound.
class Gate
{
public:
    ~Gate() { open(); }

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
} // namespace eacp::Testing
