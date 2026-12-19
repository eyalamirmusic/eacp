#pragma once

#include "../Utils/Common.h"

namespace eacp::Threads
{
class Timer
{
public:
    // Ticks on the message thread every `interval`.
    Timer(const Callback& cbToUse, Time::MS interval);
    Timer(const Callback& cbToUse, int intervalHz);

private:
    Callback callback;

    struct Native;
    Pimpl<Native> impl;

    friend void stopLiveTimers();
};
} // namespace eacp::Threads
