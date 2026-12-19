#pragma once

#include "Image.h"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace eacp::Graphics
{

// Row-major: [ m[0] m[1] m[2] ; m[3] m[4] m[5] ].
struct Affine2x3
{
    float m[6] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f};
};

// cv::resize INTER_LINEAR. Invalid for an empty source or non-positive size.
Image resizeBilinear(const Image& src, int dstWidth, int dstHeight);

// cv::warpAffine INTER_LINEAR | WARP_INVERSE_MAP, BORDER_REPLICATE: `inverse`
// maps a destination pixel to the source point it samples.
Image warpAffineInverse(const Image& src,
                        const Affine2x3& inverse,
                        int dstWidth,
                        int dstHeight);

// Mirrored horizontally. Invalid unless the rectangle lies inside src.
Image mirroredCrop(const Image& src, int x, int y, int width, int height);

// Write into `dst`, reusing its buffer; `dst` must not alias `src`.
void resizeBilinear(const Image& src, int dstWidth, int dstHeight, Image& dst);
void mirroredCrop(const Image& src, int x, int y, int width, int height, Image& dst);

// Both positive, and width * height * 4 fits an int.
constexpr bool isValidImageSize(int width, int height)
{
    constexpr auto maxPixels = (std::numeric_limits<int>::max)() / 4;
    return width > 0 && height > 0 && height <= maxPixels / width;
}

// Rounded half away from zero and clamped; NaN is 0.
constexpr std::uint8_t unitToByte(float value)
{
    if (!(value > 0.f))
        return 0;

    if (value >= 1.f)
        return 255;

    auto scaled = value * 255.f;
    auto whole = static_cast<int>(scaled);
    return static_cast<std::uint8_t>(whole + (scaled - whole >= 0.5f ? 1 : 0));
}

constexpr float byteToUnit(std::uint8_t value)
{
    return static_cast<float>(value) / 255.f;
}

// An RGBA8Unorm texel, red in the low byte; channels clamped to 0..255.
constexpr std::uint32_t packRgba8(int red, int green, int blue, int alpha = 255)
{
    auto toByte = [](int channel)
    {
        return static_cast<std::uint32_t>(
            channel < 0 ? 0 : (channel > 255 ? 255 : channel));
    };

    return toByte(red) | toByte(green) << 8 | toByte(blue) << 16
           | toByte(alpha) << 24;
}

constexpr std::uint32_t packRgba8(const Color& color)
{
    return packRgba8(unitToByte(color.r),
                     unitToByte(color.g),
                     unitToByte(color.b),
                     unitToByte(color.a));
}

constexpr Color unpackRgba8(std::uint32_t texel)
{
    auto channel = [texel](int shift)
    { return byteToUnit(static_cast<std::uint8_t>((texel >> shift) & 0xffu)); };

    return {channel(0), channel(8), channel(16), channel(24)};
}

// Rounded to nearest; a channel above its alpha saturates, alpha 0 gives 0.
constexpr std::uint8_t unpremultiplyChannel(int channel, int alpha)
{
    if (alpha <= 0)
        return 0;

    auto straight = (channel * 255 + alpha / 2) / alpha;
    return static_cast<std::uint8_t>(straight < 255 ? straight : 255);
}

// In place; a pixel of alpha 0 becomes all zeros.
void unpremultiplyRgba8(std::uint8_t* rgba, std::size_t pixelCount);

// Rows `stride` bytes apart. Empty for a null source, an invalid size or a
// stride below width * 4.
Image imageFromPremultipliedBgra(const std::uint8_t* bgra,
                                 int width,
                                 int height,
                                 std::size_t stride);

} // namespace eacp::Graphics
