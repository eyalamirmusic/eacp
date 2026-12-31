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

// As compositeOverBlackBGRA(), but keeps the image's alpha.
void premultiplyToBGRA(const Graphics::Image& image,
                       std::uint8_t* dst,
                       int width,
                       int height,
                       int dstStride);

enum class VideoCodec
{
    H264,

    // Keeps each frame's transparency. QuickTime (.mov) files only.
    HevcWithAlpha
};

// Whether this machine can write the codec. Any thread.
bool canEncode(VideoCodec codec);

struct VideoSpec
{
    int width = 0;
    int height = 0;

    // Bits per second.
    int bitrate = 0;

    int fps = 60;

    VideoCodec codec = VideoCodec::H264;
};

struct EncoderSpec
{
    VideoSpec video;
    std::optional<AudioSpec> audio;
};

enum class CaptureResult
{
    Accepted,

    // Nothing was drawn: earlier frames are still being drawn or written. The same
    // frame can be captured later, for example after waitUntilReady().
    Busy,

    // Nothing was drawn, and trying again will not help: no native capture on this
    // platform or for this view, no movie being written, or a failed writer.
    Unavailable
};

// appendImage() and appendAudio() may be called concurrently from different
// threads.
struct Encoder
{
    virtual ~Encoder() = default;

    // Overwrites `path`. False, with the file left alone and the reason logged, for
    // a codec that this machine or the file type cannot hold.
    virtual bool begin(const FilePath& path, const EncoderSpec& spec) = 0;

    // Drops the frame while the encoder is busy; call waitUntilReady() first to
    // keep every frame. A codec without alpha shows the image over black.
    virtual void appendImage(const Graphics::Image& image, double ptsSeconds) = 0;

    // Blocks until the encoder can take the block.
    virtual void appendAudio(const AudioBuffer& buffer, double ptsSeconds) = 0;

    virtual bool acceptsAudio() const = 0;

    // Blocks until appendImage() keeps its frame and captureNativeContent() has
    // room for one, or the timeout passes.
    virtual void waitUntilReady(Time::MS timeout);

    virtual bool canCaptureNativeContent(Graphics::View& view,
                                         float scale,
                                         int probeWidth,
                                         int probeHeight);

    // Main thread. Returns before the frame is drawn or written. An Accepted frame
    // reaches the file, however long the writer takes, or is counted by
    // lostFrames(). `view` may be destroyed straight after. A codec with alpha takes
    // what the view draws as premultiplied.
    virtual CaptureResult
        captureNativeContent(Graphics::View& view, float scale, double pts);

    // captureNativeContent() == Accepted. False is not always a failure: it is
    // also returned while the encoder is Busy, even for the first frame.
    virtual bool appendNativeContent(Graphics::View& view, float scale, double pts);

    // Frames accepted by captureNativeContent() since begin() that are missing
    // from the file after a GPU or writer error; all of them if the file could not
    // be completed. Any thread; final once finish() resolves.
    virtual int lostFrames() const;

    // Resolves on the main thread once the file is written, or has failed. On Linux
    // it rejects when the recording failed.
    virtual Threads::Async<void> finish() = 0;
};

OwningPointer<Encoder> makeEncoder();

} // namespace eacp::Video
