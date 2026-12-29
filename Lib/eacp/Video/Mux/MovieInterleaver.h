#pragma once

#include "Mp4Muxer.h"

#include <deque>

namespace eacp::Video
{
struct MovieInterleaverSpec
{
    Mp4MuxerSpec tracks;

    // How long the last picture lasts.
    double secondsPerPicture = 0.0;

    // The rate in tracks.audio's AudioSpecificConfig.
    int audioSampleRate = 0;
};

// Muxes the two tracks in time order from samples that arrive in any order between
// them, on a clock of the caller's: the movie starts at its earliest sample. A
// track that runs ahead is held back for a second at most. Not thread-safe.
class MovieInterleaver
{
public:
    bool open(const FilePath& path, const MovieInterleaverSpec& spec);

    // Times rise within a track and are not before startSeconds(). False when a
    // sample is rejected or a write failed.
    bool addVideo(Span<const std::uint8_t> accessUnit, double seconds);
    bool addAudio(Span<const std::uint8_t> frame,
                  double seconds,
                  std::uint32_t duration);

    // False when a write failed or there is no video. Closes the file.
    bool finish();

    // The time the movie starts at, once its first sample is written.
    std::optional<double> startSeconds() const { return start; }

private:
    struct Sample
    {
        Vector<std::uint8_t> bytes;
        double seconds = 0.0;
        std::uint32_t duration = 0;
    };

    using Track = std::deque<Sample>;

    static bool isFarAhead(const Track& track);

    Track* nextTrack();
    bool writeReady();
    bool write(Track& track);
    std::int64_t audioTimeOf(double seconds);

    Mp4Muxer muxer;
    MovieInterleaverSpec spec;
    Track video;
    Track audio;
    std::optional<double> start;

    // Where the audio track starts, in seconds and in the track's own units.
    std::optional<double> audioStart;
    std::int64_t audioStartTime = 0;

    bool finishing = false;
};
} // namespace eacp::Video
