#include "MovieInterleaver.h"

#include <algorithm>
#include <cmath>

namespace eacp::Video
{
namespace
{
constexpr auto longestHoldSeconds = 1.0;
constexpr auto mostHeldSamples = std::size_t {240};

std::int64_t toTrackUnits(double seconds, double unitsPerSecond)
{
    return std::llround(seconds * unitsPerSecond);
}
} // namespace

bool MovieInterleaver::open(const FilePath& path,
                            const MovieInterleaverSpec& specToUse)
{
    spec = specToUse;
    video.clear();
    audio.clear();
    start.reset();
    audioStart.reset();
    audioStartTime = 0;
    finishing = false;

    return muxer.open(path, spec.tracks);
}

bool MovieInterleaver::addVideo(Span<const std::uint8_t> accessUnit, double seconds)
{
    auto duration =
        toTrackUnits(spec.secondsPerPicture, spec.tracks.video.timescale);

    auto& sample = video.emplace_back();
    sample.bytes.addFrom(accessUnit);
    sample.seconds = seconds;
    sample.duration =
        static_cast<std::uint32_t>(std::max(duration, std::int64_t {1}));

    return writeReady();
}

bool MovieInterleaver::addAudio(Span<const std::uint8_t> frame,
                                double seconds,
                                std::uint32_t duration)
{
    auto& sample = audio.emplace_back();
    sample.bytes.addFrom(frame);
    sample.seconds = seconds;
    sample.duration = duration;

    return writeReady();
}

bool MovieInterleaver::finish()
{
    finishing = true;

    auto wroteSamples = writeReady();
    return muxer.finish() && wroteSamples;
}

bool MovieInterleaver::isFarAhead(const Track& track)
{
    return track.size() > mostHeldSamples
           || track.back().seconds - track.front().seconds > longestHoldSeconds;
}

MovieInterleaver::Track* MovieInterleaver::nextTrack()
{
    if (video.empty() && audio.empty())
        return nullptr;

    if (!video.empty() && !audio.empty())
        return audio.front().seconds < video.front().seconds ? &audio : &video;

    auto& waiting = video.empty() ? audio : video;
    auto hasOneTrack = !spec.tracks.audio;

    return finishing || hasOneTrack || isFarAhead(waiting) ? &waiting : nullptr;
}

bool MovieInterleaver::writeReady()
{
    while (auto* track = nextTrack())
        if (!write(*track))
            return false;

    return true;
}

std::int64_t MovieInterleaver::audioTimeOf(double seconds)
{
    if (!audioStart)
    {
        audioStart = seconds;
        audioStartTime = toTrackUnits(seconds - *start, spec.audioSampleRate);
    }

    return audioStartTime
           + toTrackUnits(seconds - *audioStart, spec.audioSampleRate);
}

bool MovieInterleaver::write(Track& track)
{
    auto sample = std::move(track.front());
    track.pop_front();

    if (!start)
        start = sample.seconds;

    if (&track == &audio)
        return muxer.appendAudio(
            sample.bytes, audioTimeOf(sample.seconds), sample.duration);

    return muxer.appendVideo(
        sample.bytes,
        toTrackUnits(sample.seconds - *start, spec.tracks.video.timescale),
        sample.duration);
}
} // namespace eacp::Video
