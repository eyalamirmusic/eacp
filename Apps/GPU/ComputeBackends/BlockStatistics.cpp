#include "BlockStatistics.h"

#include <eacp/Core/Utils/Format.h>

namespace ComputeBackendsDemo
{
namespace
{
constexpr auto windowBlocks = 1000;

std::string describeDuration(double milliseconds)
{
    return milliseconds < 1.0 ? Strings::format("{:.1f} us", milliseconds * 1000.0)
                              : Strings::format("{:.2f} ms", milliseconds);
}

template <typename Value, typename Filter>
Time::Samples
    samplesOf(const Vector<BlockRecord>& window, Value&& value, Filter&& isIncluded)
{
    auto samples = Time::Samples {};

    for (const auto& record: window)
        if (isIncluded(record))
            samples.add(value(record));

    return samples;
}

bool isReadySeen(const BlockRecord& record)
{
    return record.isReadySeen;
}
} // namespace

void BlockStatistics::add(const BlockRecord& record)
{
    auto isSameRun = window.empty()
                     || (window.back().session == record.session
                         && window.back().cost == record.cost);

    if (!isSameRun)
        window.clear();

    window.add(record);

    if (window.size() > windowBlocks)
        window.erase(window.begin());
}

int BlockStatistics::blocks() const
{
    return window.size();
}

int BlockStatistics::unseenResults() const
{
    return blocks() - readyTimes().size();
}

std::uint64_t BlockStatistics::missedDeadlines() const
{
    return window.empty() ? 0 : window.back().missedDeadlines;
}

std::uint64_t BlockStatistics::missedBlocks() const
{
    return window.empty() ? 0 : window.back().missedBlocks;
}

std::uint32_t BlockStatistics::session() const
{
    return window.empty() ? 0 : window.back().session;
}

Time::Samples BlockStatistics::callbackTimes() const
{
    return samplesOf(
        window,
        [](const BlockRecord& record) { return record.callbackMs; },
        [](const BlockRecord&) { return true; });
}

Time::Samples BlockStatistics::wakeLatenesses() const
{
    return samplesOf(
        window,
        [](const BlockRecord& record) { return record.wakeLatenessMs; },
        [](const BlockRecord&) { return true; });
}

Time::Samples BlockStatistics::readyTimes() const
{
    return samplesOf(
        window,
        [](const BlockRecord& record) { return record.readyMs; },
        isReadySeen);
}

std::string describeTimes(const Time::Samples& samples)
{
    if (samples.isEmpty())
        return "none";

    return Strings::format("median {}, p99 {}",
                           describeDuration(samples.median()),
                           describeDuration(samples.percentile(0.99)));
}
} // namespace ComputeBackendsDemo
