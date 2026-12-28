#pragma once

#include "CallbackEngine.h"

namespace ComputeBackendsDemo
{
// The most recent callbacks of one session at one cost.
class BlockStatistics
{
public:
    // Starts over at a record of another session or cost.
    void add(const BlockRecord& record);

    int blocks() const;
    int unseenResults() const;
    std::uint64_t missedDeadlines() const;
    std::uint64_t missedBlocks() const;

    // Session, or zero before any record.
    std::uint32_t session() const;

    Time::Samples callbackTimes() const;
    Time::Samples wakeLatenesses() const;
    Time::Samples readyTimes() const;

private:
    Vector<BlockRecord> window;
};

// "median 12.3 us, p99 45.6 us", in milliseconds from 1 ms up.
std::string describeTimes(const Time::Samples& samples);
} // namespace ComputeBackendsDemo
