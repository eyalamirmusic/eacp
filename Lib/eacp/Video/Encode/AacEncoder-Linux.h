#pragma once

#include "../Audio.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace eacp::Video
{
constexpr auto aacFrameLength = 1024;

// A decoder's output runs this many PCM frames behind the encoder's input; pass it
// on as Mp4AudioTrackSpec::primingFrames.
constexpr auto aacPrimingFrames = 1600u;

struct EncodedAacFrame
{
    // Raw AAC, ready for Mp4Muxer::appendAudio. Valid during the callback only.
    Span<const std::uint8_t> bytes;

    // In PCM frames, from zero.
    std::int64_t presentationTime = 0;

    // aacFrameLength, or less for the last one: the track then ends with the input.
    std::uint32_t duration = 0;
};

using AacFrameCallback = std::function<void(const EncodedAacFrame&)>;

struct AacCodecCloser
{
    void operator()(void* codec) const;
};

// AAC-LC. Frames reach the callback in order, before the call returns. Not
// thread-safe.
class AacEncoder
{
public:
    // A bitrate outside 4 to 160 kbps per channel is clamped to that range. False,
    // with the reason logged, for a rate or channel count AudioSpec rules out.
    bool begin(const AudioSpec& spec);

    // Any number of PCM frames, clamped to -1..1. A missing channel repeats the
    // last one, surplus ones are dropped. False once encoding has failed.
    bool encode(const AudioBuffer& buffer, const AacFrameCallback& onFrame);

    // Encodes what is still buffered or delayed, then stops the encoder.
    bool finish(const AacFrameCallback& onFrame);

    bool isRunning() const { return codec != nullptr; }

    Vector<std::uint8_t> audioSpecificConfig() const;

private:
    void buffer(const AudioBuffer& source, int firstFrame, int numFrames);
    bool encodePending(std::uint32_t duration, const AacFrameCallback& onFrame);

    std::unique_ptr<void, AacCodecCloser> codec;
    AudioSpec spec;
    Vector<std::int16_t> pending;
    int numPendingFrames = 0;
    std::int64_t numInputFrames = 0;
    std::int64_t nextFrameTime = 0;
    Vector<std::uint8_t> output;
};
} // namespace eacp::Video
