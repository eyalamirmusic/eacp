#pragma once

#include <eacp/Core/Utils/Common.h>

#include <cstdint>
#include <optional>

namespace eacp::Video::Mp4
{
enum class Mp4Brand
{
    Mp4,
    QuickTime
};

struct TrackChunk
{
    std::uint64_t fileOffset = 0;
    std::uint32_t sampleCount = 0;
};

// Times in timescale units.
struct TrackTables
{
    std::uint64_t mediaDuration() const;
    std::uint64_t playedDuration() const;

    std::uint32_t timescale = 0;

    // Where playback of the track starts on the movie timeline.
    std::uint64_t startTime = 0;

    // How far into the media playback starts.
    std::uint64_t skippedDuration = 0;

    Vector<std::uint32_t> sampleSizes;
    Vector<std::uint32_t> sampleDurations;

    // Sample numbers from one; empty when every sample is a keyframe.
    Vector<std::uint32_t> keyframes;

    Vector<TrackChunk> chunks;
};

struct AvcTrack
{
    TrackTables tables;
    int width = 0;
    int height = 0;

    // The avcC payload.
    Vector<std::uint8_t> config;
};

struct AacTrack
{
    TrackTables tables;
    int numChannels = 0;
    Vector<std::uint8_t> audioSpecificConfig;
};

struct Movie
{
    Mp4Brand brand = Mp4Brand::Mp4;
    AvcTrack video;
    std::optional<AacTrack> audio;
};

Vector<std::uint8_t> makeFileTypeBox(Mp4Brand brand);
Vector<std::uint8_t> makeMovieBox(const Movie& movie);
} // namespace eacp::Video::Mp4
