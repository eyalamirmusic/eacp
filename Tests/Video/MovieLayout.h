#pragma once

#include "Mp4MuxerCommon.h"

namespace Mp4MuxerTests
{
struct PlacedSample
{
    std::uint64_t fileOffset = 0;

    // When a player shows or plays it.
    double seconds = 0.0;
};

inline double timescaleIn(ByteSpan headerBox)
{
    auto isLong = readBE(headerBox, 0, 1) == 1;
    return (double) readBE(headerBox, isLong ? 20 : 12, 4);
}

// How far the edit list moves the samples of a track along the movie.
inline double editShiftOf(const MuxedFile& movie, int trackIndex)
{
    constexpr auto emptyEdit = std::uint64_t {0xFFFFFFFF};
    constexpr auto entrySize = 12;

    auto track = movie.track(trackIndex);
    auto edits = boxAt(track, {"edts", "elst"});

    if (edits.empty())
        return 0.0;

    auto shift = 0.0;
    auto movieTimescale = timescaleIn(boxAt(movie.bytes(), {"moov", "mvhd"}));
    auto trackTimescale = timescaleIn(boxAt(track, {"mdia", "mdhd"}));

    for (auto entry = 8; entry + entrySize <= edits.size(); entry += entrySize)
    {
        auto mediaTime = readBE(edits, entry + 4, 4);

        if (mediaTime == emptyEdit)
            shift += (double) readBE(edits, entry, 4) / movieTimescale;
        else
            shift -= (double) mediaTime / trackTimescale;
    }

    return shift;
}

inline Vector<double> sampleTimesOf(const MuxedFile& movie, int trackIndex)
{
    auto times = Vector<double> {};
    auto runs = movie.sampleTable(trackIndex, "stts");
    auto timescale = timescaleIn(boxAt(movie.track(trackIndex), {"mdia", "mdhd"}));
    auto shift = editShiftOf(movie, trackIndex);
    auto time = std::uint64_t {0};

    for (auto run = 8; run + 8 <= runs.size(); run += 8)
    {
        for (auto i = std::uint64_t {0}; i < readBE(runs, run, 4); ++i)
        {
            times.push_back((double) time / timescale + shift);
            time += readBE(runs, run + 4, 4);
        }
    }

    return times;
}

// In file order within the track. Needs 32-bit chunk offsets.
inline Vector<PlacedSample> samplesOf(const MuxedFile& movie, int trackIndex)
{
    auto samples = Vector<PlacedSample> {};
    auto times = sampleTimesOf(movie, trackIndex);
    auto sizes = movie.sampleTable(trackIndex, "stsz");
    auto chunkOffsets = movie.sampleTable(trackIndex, "stco");
    auto chunkRuns = movie.sampleTable(trackIndex, "stsc");
    auto numChunks = (int) readBE(chunkOffsets, 4, 4);
    auto run = 8;

    for (auto chunk = 1; chunk <= numChunks; ++chunk)
    {
        while (run + 24 <= chunkRuns.size()
               && readBE(chunkRuns, run + 12, 4) <= (std::uint64_t) chunk)
            run += 12;

        auto offset = readBE(chunkOffsets, 4 + chunk * 4, 4);
        auto numSamples = (int) readBE(chunkRuns, run + 4, 4);

        for (auto i = 0; i < numSamples && samples.size() < times.size(); ++i)
        {
            auto index = samples.size();
            samples.push_back({offset, times[index]});
            offset += readBE(sizes, 12 + index * 4, 4);
        }
    }

    return samples;
}

// The furthest any sample of a two-track movie lies behind one stored before it,
// in seconds.
inline double worstInterleaving(const MuxedFile& movie)
{
    auto samples = samplesOf(movie, 0);
    samples.addFrom(samplesOf(movie, 1));
    std::ranges::sort(samples, {}, &PlacedSample::fileOffset);

    auto latest = 0.0;
    auto worst = 0.0;

    for (auto& sample: samples)
    {
        latest = std::max(latest, sample.seconds);
        worst = std::max(worst, latest - sample.seconds);
    }

    return worst;
}
} // namespace Mp4MuxerTests
