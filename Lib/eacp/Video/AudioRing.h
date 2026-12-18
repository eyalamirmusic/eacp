#pragma once

#include "Audio.h"

#include <atomic>

namespace eacp::Video
{

// Single producer, single consumer; a block that does not fit is dropped whole.
class AudioRing
{
public:
    // Call before either thread runs.
    void prepare(int numChannels, int capacityFrames);

    // Producer thread; never allocates or blocks.
    bool write(const AudioBuffer& buffer) noexcept;

    // Consumer thread; the result stays valid until the next read().
    AudioBuffer read(int maxFrames) noexcept;

    std::int64_t framesRead() const noexcept;

    int available() const noexcept;

    int droppedFrames() const noexcept;

private:
    Vector<float> samples;
    Vector<float> scratch;
    Vector<const float*> scratchChannels;

    int channelCount = 0;
    int capacity = 0;

    std::atomic<std::int64_t> writeIndex {0};
    std::atomic<std::int64_t> readIndex {0};
    std::atomic<int> dropped {0};
};

} // namespace eacp::Video
