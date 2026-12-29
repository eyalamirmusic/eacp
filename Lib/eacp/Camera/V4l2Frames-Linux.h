#pragma once

#include "Camera.h"
#include "MotionJpeg-Linux.h"

#include <eacp/Graphics/Image/Image.h>

#include <linux/videodev2.h>

namespace eacp::Cameras::V4l2
{
inline constexpr auto maxFrameDimension = 16384;

struct YuvEncoding
{
    bool operator==(const YuvEncoding&) const = default;

    YuvMatrix matrix = YuvMatrix::BT601;
    bool fullRange = true;
};

bool isDeliverable(std::uint32_t fourcc);

YuvEncoding encodingOf(const v4l2_pix_format& format);

// Rows bytesPerRow apart; `data` may be shorter than the frame it claims.
struct RawFrame
{
    Span<const std::uint8_t> data;
    std::uint32_t fourcc = 0;
    int width = 0;
    int height = 0;
    int bytesPerRow = 0;
    YuvEncoding encoding;
};

// False for a size or stride no frame can have.
bool describeRawFrame(const v4l2_pix_format& format, RawFrame& frame);

// Tightly packed. A YUV source or an NV12 result drops an odd last row or column.
struct PackedFrame
{
    Vector<std::uint8_t> pixels;
    int width = 0;
    int height = 0;
    PixelFormat format = PixelFormat::BGRA8;
    YuvEncoding encoding;
};

class FrameConverter
{
public:
    // False for a corrupt or short frame, which leaves `out` unspecified.
    bool convert(const RawFrame& raw, PixelFormat wanted, PackedFrame& out);

private:
    bool convertRgb(const RawFrame& raw, PixelFormat wanted, PackedFrame& out);
    bool convertYuv(const RawFrame& raw, PixelFormat wanted, PackedFrame& out);

    MotionJpegDecoder jpeg;
    Vector<std::uint8_t> scratch;
    Graphics::Image rgba;
};
} // namespace eacp::Cameras::V4l2
