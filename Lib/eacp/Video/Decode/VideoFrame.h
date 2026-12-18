#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp::Video
{
enum class FramePixelFormat
{
    BGRA8,

    // Luma rows, then interleaved Cb/Cr rows at half resolution, sharing
    // bytesPerRow.
    NV12
};

int framePixelBytes(FramePixelFormat format, int width, int height);

enum class YuvMatrix
{
    BT601,
    BT709
};

//     R = y + redV * v
//     G = y - greenU * u - greenV * v
//     B = y + blueU * u
//
// with y, u and v offset and scaled from the raw 0-1 samples.
struct YuvTransform
{
    float lumaOffset = 0.0f;
    float lumaScale = 1.0f;
    float chromaOffset = 0.0f;
    float chromaScale = 1.0f;

    float redV = 0.0f;
    float greenU = 0.0f;
    float greenV = 0.0f;
    float blueU = 0.0f;
};

// fullRange: 0-255 rather than video levels (luma 16-235, chroma 16-240).
YuvTransform yuvTransformFor(YuvMatrix matrix, bool fullRange);

YuvMatrix yuvMatrixForHeight(int height);

struct FrameInfo
{
    int width = 0;
    int height = 0;

    // Seconds from the start of the file; a duration of 0 means unknown.
    double seconds = 0.0;
    double duration = 0.0;

    int bytesPerRow = 0;

    FramePixelFormat format = FramePixelFormat::BGRA8;

    YuvMatrix yuvMatrix = YuvMatrix::BT709;
    bool fullRangeYuv = false;
};

// Reference counted: copies share the same pixels.
class VideoFrame
{
public:
    using Releaser = std::function<void(void*)>;

    VideoFrame() = default;

    // Takes over one retain on `buffer`; `release` runs once the last copy is
    // destroyed.
    static VideoFrame
        fromNativeBuffer(void* buffer, Releaser release, const FrameInfo& info);

    static VideoFrame fromPixels(Vector<std::uint8_t> pixels, const FrameInfo& info);

    // Do not write to `pixels` again until its use_count() drops back to one.
    static VideoFrame fromPixelBuffer(std::shared_ptr<Vector<std::uint8_t>> pixels,
                                      const FrameInfo& info);

    bool isValid() const;

    const FrameInfo& info() const;

    int width() const;
    int height() const;
    double seconds() const;
    double duration() const;
    int bytesPerRow() const;
    FramePixelFormat format() const;

    YuvTransform yuvTransform() const;

    // A frame with no duration covers every time from its own on.
    bool covers(double time) const;

    // Null for CPU pixels; valid while any copy of this frame is alive.
    void* nativeBuffer() const;

    // Null on the native-buffer path.
    const std::uint8_t* pixels() const;

    // Null unless the format is NV12.
    const std::uint8_t* chromaPlane() const;

private:
    struct Payload;

    std::shared_ptr<const Payload> payload;
};
} // namespace eacp::Video
