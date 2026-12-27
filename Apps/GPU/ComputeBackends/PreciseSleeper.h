#pragma once

#include <eacp/Core/Utils/Pimpl.h>
#include <eacp/Core/Utils/Time.h>

namespace ComputeBackendsDemo
{
using namespace eacp;

// For one thread; construction may allocate, waitUntil() never does.
class PreciseSleeper
{
public:
    PreciseSleeper();

    // Never returns early.
    void waitUntil(Time::Instant wakeTime);

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace ComputeBackendsDemo
