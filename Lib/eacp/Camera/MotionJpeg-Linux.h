#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp::Cameras::V4l2
{
// What a walk over the segments of a complete baseline JPEG finds.
struct JpegSummary
{
    int width = 0;
    int height = 0;
    int firstScanOffset = 0;

    // Up to and including the end-of-image marker.
    int byteCount = 0;

    bool hasHuffmanTables = false;
};

// Empty for a truncated, malformed, progressive or multi-image stream.
std::optional<JpegSummary> summariseJpeg(Span<const std::uint8_t> data);

// Safe on untrusted data.
class MotionJpegDecoder
{
public:
    // Writes the top-left even(width) x even(height) as packed NV12, keeping the
    // stream's own YCbCr. False for data that is not a whole frame of that size.
    bool decodeToNv12(Span<const std::uint8_t> data,
                      int width,
                      int height,
                      std::uint8_t* out);

private:
    Vector<std::uint8_t> withTables;
};
} // namespace eacp::Cameras::V4l2
