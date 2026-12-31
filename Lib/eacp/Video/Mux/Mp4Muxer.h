#pragma once

#include "AvcBitstream.h"
#include "MovieBox.h"

#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Core/Utils/FileWriter.h>

#include <cstdint>
#include <optional>

namespace eacp::Video
{
struct Mp4VideoTrackSpec
{
    int width = 0;
    int height = 0;

    // Units per second.
    std::uint32_t timescale = 90000;
};

struct Mp4AudioTrackSpec
{
    // AAC-LC at 44100 or 48000 Hz, one or two channels. The track's timescale is
    // the sample rate.
    Vector<std::uint8_t> audioSpecificConfig;

    // The encoder's delay in PCM frames. Playback skips it, so that the time of
    // the track's first AAC frame is where the first PCM frame is heard.
    std::uint32_t primingFrames = 0;
};

struct Mp4MuxerSpec
{
    Mp4VideoTrackSpec video;
    std::optional<Mp4AudioTrackSpec> audio;
};

// Writes H.264 without B-frames and optional AAC-LC to a file that is playable
// only after finish(). Not thread-safe.
class Mp4Muxer
{
public:
    // The extension picks the format: .mp4 for MP4, anything else for QuickTime.
    bool open(const FilePath& path, const Mp4MuxerSpec& spec);

    // One Annex B access unit, times in timescale units. False when it is rejected
    // or a write failed.
    bool appendVideo(Span<const std::uint8_t> accessUnit,
                     std::int64_t presentationTime,
                     std::uint32_t duration);

    // One raw AAC frame, without an ADTS header.
    bool appendAudio(Span<const std::uint8_t> frame,
                     std::int64_t presentationTime,
                     std::uint32_t duration = 1024);

    // False when a write failed or there is no video. Closes the file.
    bool finish();

    bool isOpen() const { return file.has_value(); }

private:
    struct SampleTime
    {
        std::int64_t start = 0;
        std::uint32_t duration = 0;
    };

    struct TrackWriter
    {
        bool accepts(const SampleTime& time) const;
        void add(const SampleTime& time,
                 std::uint32_t size,
                 std::uint64_t fileOffset,
                 bool startsChunk);
        bool isChunkFull() const;

        Mp4::TrackTables tables;
        std::int64_t lastStart = 0;
        std::int64_t chunkStart = 0;
    };

    bool write(Span<const std::uint8_t> bytes);
    bool writeSample(TrackWriter& track,
                     Span<const std::uint8_t> bytes,
                     const SampleTime& time);
    bool writeMovie();

    std::optional<FileWriter> file;
    Mp4MuxerSpec spec;
    Mp4::Mp4Brand brand = Mp4::Mp4Brand::Mp4;
    Mp4::AvcParameterSets parameterSets;
    TrackWriter video;
    TrackWriter audio;
    const TrackWriter* lastWritten = nullptr;
    std::uint64_t mediaDataStart = 0;
    std::uint64_t filePosition = 0;
    bool writeFailed = false;
};
} // namespace eacp::Video
