#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp::Video
{

// Borrowed planar float audio: one pointer per channel.
struct AudioBuffer
{
    constexpr Span<const float> channel(int index) const
    {
        return {channels[index], numFrames};
    }

    constexpr bool isValid() const
    {
        return channels != nullptr && numChannels > 0 && numFrames > 0;
    }

    const float* const* channels = nullptr;
    int numChannels = 0;
    int numFrames = 0;
};

// Portable bounds: 44100 or 48000 Hz, one or two channels.
struct AudioSpec
{
    int sampleRate = 48000;
    int numChannels = 2;

    // Bits per second; 0 picks 64 kbps per channel.
    int bitrate = 0;

    // In frames: how far the audio track is delayed behind the picture.
    int latencyFrames = 0;

    bool operator==(const AudioSpec&) const = default;
};

int audioBitrateFor(const AudioSpec& spec);

double audioTimeFor(std::int64_t frameIndex,
                    double anchorSeconds,
                    const AudioSpec& spec);

} // namespace eacp::Video
