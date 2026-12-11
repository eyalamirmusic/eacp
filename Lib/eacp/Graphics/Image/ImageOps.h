#pragma once

#include "Image.h"

#include <cstddef>
#include <cstdint>
#include <limits>

// Bilinear resampling on Graphics::Image, reproducing the exact OpenCV semantics
// that image-processing pipelines (e.g. ML preprocessing) are validated against,
// so they can drop the OpenCV dependency: cv::resize INTER_LINEAR with half-pixel
// centres, and cv::warpAffine INTER_LINEAR | WARP_INVERSE_MAP with
// BORDER_REPLICATE. Both operate on straight-alpha 8-bit RGBA.
namespace eacp::Graphics
{

// A 2x3 affine matrix, row-major: [ m[0] m[1] m[2] ; m[3] m[4] m[5] ].
struct Affine2x3
{
    float m[6] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f};
};

// Bilinear resize matching cv::resize(..., INTER_LINEAR): the source coordinate
// for a destination pixel d is (d + 0.5) * srcSize / dstSize - 0.5, with
// out-of-range taps edge-clamped. Returns an invalid image for an empty source
// or non-positive size.
Image resizeBilinear(const Image& src, int dstWidth, int dstHeight);

// Affine warp matching cv::warpAffine(..., INTER_LINEAR | WARP_INVERSE_MAP,
// BORDER_REPLICATE). `inverse` maps a destination pixel (dx, dy) DIRECTLY to the
// source coordinate it samples: srcX = m0*dx + m1*dy + m2, srcY = m3*dx + m4*dy +
// m5. Bilinear, with the four taps edge-clamped (border replicate).
Image warpAffineInverse(const Image& src,
                        const Affine2x3& inverse,
                        int dstWidth,
                        int dstHeight);

// Crop the rectangle (x, y, width, height) out of src and mirror it horizontally
// (selfie view) in a single pass. Mirroring commutes with a centred crop, so this
// equals mirroring the whole source then cropping, at a fraction of the per-pixel
// work. Returns an invalid image if the rectangle is not fully inside src.
Image mirroredCrop(const Image& src, int x, int y, int width, int height);

// Reuse overloads: write the result into `dst`, recycling its storage. When
// `dst` already holds the destination size there is no allocation and no
// zero-fill (see Image::prepareForOverwrite) -- only the fill done by the
// optimized simd kernel remains. Semantics otherwise match the returning
// overloads above (`dst` is left empty on invalid input). Intended for
// per-frame pipelines that recycle one destination image across calls. `dst`
// must not alias `src`.
void resizeBilinear(const Image& src, int dstWidth, int dstHeight, Image& dst);
void mirroredCrop(const Image& src, int x, int y, int width, int height, Image& dst);

// Whether width x height RGBA8 pixels fit an Image: both positive, and the
// byte count width * height * 4 within an int (ImageData is int-sized).
constexpr bool isValidImageSize(int width, int height)
{
    constexpr auto maxPixels = (std::numeric_limits<int>::max)() / 4;
    return width > 0 && height > 0 && height <= maxPixels / width;
}

// A 0..1 value as a byte, rounded to nearest (halves away from zero) and
// clamped; NaN is 0.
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

// A byte as a 0..1 value, the inverse of unitToByte for every byte.
constexpr float byteToUnit(std::uint8_t value)
{
    return static_cast<float>(value) / 255.f;
}

// One RGBA8Unorm texel as the uint32 a texture upload takes: red in the low
// byte and alpha in the high one, so its bytes lie R, G, B, A in memory on the
// little-endian hosts eacp runs on. Each channel is clamped to 0..255.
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

// A Color as an RGBA8Unorm texel, each channel by unitToByte.
constexpr std::uint32_t packRgba8(const Color& color)
{
    return packRgba8(unitToByte(color.r),
                     unitToByte(color.g),
                     unitToByte(color.b),
                     unitToByte(color.a));
}

// The inverse of packRgba8: an RGBA8Unorm texel, red in the low byte, as a
// Color, each channel by byteToUnit.
constexpr Color unpackRgba8(std::uint32_t texel)
{
    auto channel = [texel](int shift)
    { return byteToUnit(static_cast<std::uint8_t>((texel >> shift) & 0xffu)); };

    return {channel(0), channel(8), channel(16), channel(24)};
}

// The straight value of a premultiplied channel, rounded to nearest. A
// channel above its alpha (not a valid premultiplied pixel) saturates at 255,
// and alpha 0 gives 0.
constexpr std::uint8_t unpremultiplyChannel(int channel, int alpha)
{
    if (alpha <= 0)
        return 0;

    auto straight = (channel * 255 + alpha / 2) / alpha;
    return static_cast<std::uint8_t>(straight < 255 ? straight : 255);
}

// Premultiplied RGBA8 to straight RGBA8 in place, by unpremultiplyChannel: a
// pixel of alpha 0 becomes all zeros, and alpha is kept.
void unpremultiplyRgba8(std::uint8_t* rgba, std::size_t pixelCount);

// A straight RGBA Image from premultiplied BGRA8 rows `stride` bytes apart
// (what D3D, Metal, Vulkan and WPE read back), by unpremultiplyChannel. Returns
// an empty image for a null source, an invalid size or a stride below
// width * 4.
Image imageFromPremultipliedBgra(const std::uint8_t* bgra,
                                 int width,
                                 int height,
                                 std::size_t stride);

} // namespace eacp::Graphics
