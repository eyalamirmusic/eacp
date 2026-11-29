#include "Audio.h"

namespace eacp::Video
{

int audioBitrateFor(const AudioSpec& spec)
{
    return spec.bitrate > 0 ? spec.bitrate : 64'000 * spec.numChannels;
}

double audioTimeFor(std::int64_t frameIndex,
                    double anchorSeconds,
                    const AudioSpec& spec)
{
    auto frames = static_cast<double>(frameIndex + spec.latencyFrames);
    return anchorSeconds + frames / spec.sampleRate;
}

} // namespace eacp::Video
