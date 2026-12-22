#include "ScreenAwake.h"
#include "../Threads/EventLoop.h"
#include "../Threads/Mutex.h"

namespace eacp::Apps
{
namespace
{
struct Holders
{
    Threads::Mutex mutex;
    int count = 0;

    // Main thread only.
    bool applied = false;
};

Holders& holders()
{
    static auto instance = Holders {};
    return instance;
}

void applyOnMainThread()
{
    auto& state = holders();
    auto wanted = isScreenKeptAwake();

    if (wanted == state.applied)
        return;

    state.applied = wanted;
    Detail::setPlatformScreenAwake(wanted);
}

void addHolders(int delta)
{
    {
        auto& state = holders();
        auto lock = Threads::ScopedLock {state.mutex};
        state.count += delta;
    }

    Threads::callOnMessageThread(applyOnMainThread);
}
} // namespace

KeepScreenAwake::KeepScreenAwake()
{
    addHolders(1);
}

KeepScreenAwake::~KeepScreenAwake()
{
    if (holding)
        addHolders(-1);
}

KeepScreenAwake::KeepScreenAwake(KeepScreenAwake&& other) noexcept
    : holding(other.holding)
{
    other.holding = false;
}

KeepScreenAwake& KeepScreenAwake::operator=(KeepScreenAwake&& other) noexcept
{
    if (this != &other)
    {
        if (holding)
            addHolders(-1);

        holding = other.holding;
        other.holding = false;
    }

    return *this;
}

bool canKeepScreenAwake()
{
    return Detail::platformCanKeepScreenAwake();
}

bool isScreenKeptAwake()
{
    auto& state = holders();
    auto lock = Threads::ScopedLock {state.mutex};
    return state.count > 0;
}
} // namespace eacp::Apps
