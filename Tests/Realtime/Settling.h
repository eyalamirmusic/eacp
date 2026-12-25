#pragma once

#include <eacp/Core/Core.h>
#include <eacp/TestSupport/Gate.h>

namespace RealtimeTests
{
// Until the worker behind a hand-off has processed every queued block.
template <typename HandOff>
bool waitUntilSettled(const HandOff& handOff)
{
    using namespace eacp;

    auto isSettled = [&] { return handOff.isReady() && handOff.isWorkerAsleep(); };
    return Time::waitUntil(isSettled, Testing::threadTestBound, Time::MS {1});
}
} // namespace RealtimeTests
