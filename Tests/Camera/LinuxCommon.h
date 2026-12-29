#pragma once

#include "Common.h"

#include <eacp/Camera/V4l2Device-Linux.h>
#include <eacp/Camera/V4l2Frames-Linux.h>
#include <eacp/Core/Utils/Containers.h>

namespace CameraTests
{
namespace V4l2 = eacp::Cameras::V4l2;

using Bytes = eacp::Vector<std::uint8_t>;

struct Rgb
{
    int r = 0;
    int g = 0;
    int b = 0;
};

inline constexpr auto rowPaddingByte = std::uint8_t {0xEE};

// width x height pixels of repeating four-byte groups, each two pixels wide.
inline Bytes solidPairs(int width,
                        int height,
                        int bytesPerRow,
                        const std::uint8_t (&group)[4])
{
    auto bytes = Bytes {};
    bytes.resize(bytesPerRow * height, rowPaddingByte);

    for (auto y = 0; y < height; ++y)
        for (auto x = 0; x < (width + 1) / 2 * 4; ++x)
            bytes[y * bytesPerRow + x] = group[x % 4];

    return bytes;
}

inline bool isNear(int actual, int expected, int tolerance)
{
    return std::abs(actual - expected) <= tolerance;
}

inline bool isSolidBgra(eacp::Span<const std::uint8_t> pixels,
                        int width,
                        int height,
                        Rgb color,
                        int tolerance)
{
    if ((int) pixels.size() != width * height * 4 || pixels.size() == 0)
        return false;

    for (auto offset = 0; offset < (int) pixels.size(); offset += 4)
        if (!isNear(pixels[offset], color.b, tolerance)
            || !isNear(pixels[offset + 1], color.g, tolerance)
            || !isNear(pixels[offset + 2], color.r, tolerance)
            || pixels[offset + 3] != 255)
            return false;

    return true;
}

inline bool isSolidNv12(eacp::Span<const std::uint8_t> pixels,
                        int width,
                        int height,
                        int luma,
                        int cb,
                        int cr,
                        int tolerance)
{
    if ((int) pixels.size() != width * height * 3 / 2 || pixels.size() == 0)
        return false;

    for (auto offset = 0; offset < width * height; ++offset)
        if (!isNear(pixels[offset], luma, tolerance))
            return false;

    for (auto offset = width * height; offset < (int) pixels.size(); offset += 2)
        if (!isNear(pixels[offset], cb, tolerance)
            || !isNear(pixels[offset + 1], cr, tolerance))
            return false;

    return true;
}

// A 4:2:2 baseline JPEG of one colour, the layout webcams send, without the
// Huffman tables many of them leave out.
Bytes solidJpeg422(int width, int height, int luma, int cb, int cr);
} // namespace CameraTests
