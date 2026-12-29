#include "PresentationQueue.h"

#include <algorithm>
#include <numeric>

namespace eacp::Video
{
PresentationQueue::PresentationQueue(const Vector<Mp4Sample>& samples)
{
    order.resize(samples.size());
    positions.resize(samples.size());
    times.reserve(samples.size());
    sampleDurations.reserve(samples.size());

    std::iota(order.begin(), order.end(), 0);
    std::ranges::stable_sort(
        order, {}, [&](int sample) { return samples[sample].presentationTime; });

    for (auto position = 0; position < order.size(); ++position)
    {
        auto& sample = samples[order[position]];
        positions[order[position]] = position;
        times.push_back(sample.presentationTime);
        sampleDurations.push_back(sample.duration);
    }
}

bool PresentationQueue::reorders() const
{
    return !std::ranges::is_sorted(order);
}

int PresentationQueue::sampleAt(std::int64_t time) const
{
    auto after = std::ranges::upper_bound(times, time);
    auto position = static_cast<int>(after - times.begin()) - 1;
    return order[std::max(position, 0)];
}

std::int64_t PresentationQueue::durationOf(int sample) const
{
    auto position = positions[sample];

    if (position + 1 < times.size() && times[position + 1] > times[position])
        return times[position + 1] - times[position];

    return sampleDurations[position];
}

void PresentationQueue::restart(int firstSample)
{
    held.clear();
    first = firstSample;
    next = 0;
    skipEarlierSamples();
}

void PresentationQueue::skipEarlierSamples()
{
    while (next < order.size() && order[next] < first)
        ++next;
}

bool PresentationQueue::add(int sample, VideoFrame frame)
{
    if (sample < first || sample >= positions.size() || positions[sample] < next)
        return false;

    auto position = positions[sample];
    auto isSamePosition = [&](const HeldFrame& other)
    { return other.position == position; };

    if (std::ranges::any_of(held, isSamePosition))
        return false;

    held.push_back({position, std::move(frame)});
    return true;
}

std::optional<VideoFrame> PresentationQueue::takeNext()
{
    auto due = std::ranges::find(held, next, &HeldFrame::position);

    if (due == held.end())
        return {};

    auto frame = std::move(due->frame);
    held.erase(due);
    ++next;
    skipEarlierSamples();
    return frame;
}
} // namespace eacp::Video
