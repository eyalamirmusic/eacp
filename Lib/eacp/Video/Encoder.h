#pragma once

#include "Audio.h"

#include <eacp/Core/Threads/Async.h>
#include <eacp/Core/Utils/FilePath.h>

#include <cstdint>
#include <optional>

namespace eacp::Graphics
{
class Image;
class View;
} // namespace eacp::Graphics

namespace eacp::Video
{

// dstStride is in bytes; the image must be at least width x height.
void compositeOverBlackBGRA(const Graphics::Image& image,
                            std::uint8_t* dst,
                            int width,
                            int height,
                            int dstStride);

struct VideoSpec
{
    int width = 0;
    int height = 0;

    // Bits per second.
    int bitrate = 0;

    int fps = 60;
};

struct EncoderSpec
{
    VideoSpec video;
    std::optional<AudioSpec> audio;
};

// appendImage() and appendAudio() may be called concurrently from different
// threads.
struct Encoder
{
    virtual ~Encoder() = default;

    virtual bool begin(const FilePath& path, const EncoderSpec& spec) = 0;

    // Drops the frame while the encoder is busy; call waitUntilReady() first to
    // keep every frame.
    virtual void appendImage(const Graphics::Image& image, double ptsSeconds) = 0;

    // Blocks until the encoder can take the block.
    virtual void appendAudio(const AudioBuffer& buffer, double ptsSeconds) = 0;

    virtual bool acceptsAudio() const = 0;

    virtual void waitUntilReady(Time::MS timeout);

    virtual bool canCaptureNativeContent(Graphics::View& view,
                                         float scale,
                                         int probeWidth,
                                         int probeHeight);
    virtual bool appendNativeContent(Graphics::View& view, float scale, double pts);

    // Resolves on the main thread once the file is written.
    virtual Threads::Async<void> finish() = 0;
};

OwningPointer<Encoder> makeEncoder();

} // namespace eacp::Video
