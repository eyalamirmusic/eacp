#pragma once

#include "VideoFrame.h"

#include <eacp/Core/Utils/FilePath.h>

namespace eacp::Video
{
struct VideoInfo
{
    // Before display rotation.
    int width = 0;
    int height = 0;

    // Seconds; 0 when unknown.
    double duration = 0.0;

    // 0 when unknown or variable.
    double frameRate = 0.0;

    // Clockwise: 0, 90, 180 or 270. The decoded pixels are unrotated.
    int rotationDegrees = 0;
};

enum class SeekMode
{
    Accurate,

    // Backends may treat this as Accurate.
    Keyframe
};

// Not thread-safe.
struct Decoder
{
    virtual ~Decoder() = default;

    virtual bool open(const FilePath& path) = 0;

    virtual VideoInfo info() const = 0;

    // False at the end of the stream or on a decode error.
    virtual bool nextFrame(VideoFrame& out) = 0;

    // Also clears the end-of-stream condition.
    virtual void seek(double seconds, SeekMode mode) = 0;
};

// Never null; a backend that cannot work fails open().
OwningPointer<Decoder> makeDecoder();
} // namespace eacp::Video
