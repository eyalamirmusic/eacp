#pragma once

#include <eacp/Core/Utils/Common.h>
#include <eacp/Core/Utils/MemoryMappedFile.h>
#include <eacp/Core/Utils/Range.h>

#include <cstdint>
#include <optional>
#include <string>

namespace eacp::Video
{
enum class Mp4Codec
{
    Unknown,
    H264,
    Hevc
};

// Times in the track's timescale units.
struct Mp4Sample
{
    Range<std::uint64_t> byteRange;

    std::int64_t decodeTime = 0;

    // On the movie's timeline, edit list applied. A sample that is over by zero
    // is not shown.
    std::int64_t presentationTime = 0;

    std::uint32_t duration = 0;
    bool keyframe = false;
};

struct Mp4Colour
{
    // A matrix_coefficients value of ISO/IEC 23091-2; 2 means unspecified.
    int matrix = 2;
    bool fullRange = false;
};

struct Mp4TrackInfo
{
    Mp4Codec codec = Mp4Codec::Unknown;

    // The avcC or hvcC payload, verbatim.
    Vector<std::uint8_t> codecConfig;

    int width = 0;
    int height = 0;

    // Clockwise: 0, 90, 180 or 270.
    int rotationDegrees = 0;

    // What the container says, which the codec's own headers may contradict.
    std::optional<Mp4Colour> colour;

    // Units per second.
    std::uint32_t timescale = 0;

    // Of the media, before any edit list; in timescale units, 0 when unknown.
    std::uint64_t duration = 0;

    // Samples from this presentation time on are not shown.
    std::optional<std::int64_t> presentationEnd;

    // What the file asks for that the samples do not reflect, empty when nothing.
    std::string unsupportedFeature;
};

struct Mp4AudioInfo
{
    bool present = false;

    // Units per second, and the track length in them.
    std::uint32_t timescale = 0;
    std::uint64_t duration = 0;

    int numChannels = 0;
    int sampleRate = 0;

    constexpr double seconds() const
    {
        return timescale > 0 ? static_cast<double>(duration) / timescale : 0.0;
    }
};

// Fragmented files are not supported.
class Mp4Demuxer
{
public:
    bool open(const FilePath& path);

    // `fileBytes` must outlive every later sampleBytes() call.
    bool parse(Span<const std::uint8_t> fileBytes);

    constexpr bool isValid() const { return valid; }

    constexpr const Mp4TrackInfo& track() const { return trackInfo; }

    constexpr const Mp4AudioInfo& audioTrack() const { return audioInfo; }

    // In decode order.
    constexpr const Vector<Mp4Sample>& samples() const { return sampleList; }

    // Empty for an out-of-range index.
    Span<const std::uint8_t> sampleBytes(int index) const;

    double toSeconds(std::int64_t timeUnits) const;

private:
    std::optional<MemoryMappedFile> file;
    Span<const std::uint8_t> fileData;
    Mp4TrackInfo trackInfo;
    Mp4AudioInfo audioInfo;
    Vector<Mp4Sample> sampleList;
    bool valid = false;
};
} // namespace eacp::Video
