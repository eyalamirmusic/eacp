#pragma once

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Time.h>

namespace eacp::Testing
{
inline constexpr auto threadTestBound = eacp::Time::MS {30000};

// One-shot latch; opens on destruction. wait() gives up after threadTestBound.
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
