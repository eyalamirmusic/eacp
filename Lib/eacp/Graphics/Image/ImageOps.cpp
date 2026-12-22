#include "ImageOps.h"

#include <ESIMD/ESIMD.h>

namespace eacp::Graphics
{
namespace
{
constexpr auto reciprocalBits = 24;

constexpr Array<std::uint32_t, 256> makeRoundedUpAlphaReciprocals()
{
    auto reciprocals = Array<std::uint32_t, 256> {};

    for (auto alpha = 1; alpha < 256; ++alpha)
        reciprocals[alpha] =
            static_cast<std::uint32_t>(((1 << reciprocalBits) + alpha - 1) / alpha);

    return reciprocals;
}

constexpr auto alphaReciprocals = makeRoundedUpAlphaReciprocals();

std::uint8_t
    unpremultiplyByReciprocal(int channel, int alpha, std::uint64_t reciprocal)
{
    auto numerator = static_cast<std::uint64_t>(channel * 255 + alpha / 2);
    auto straight = (numerator * reciprocal) >> reciprocalBits;
    return static_cast<std::uint8_t>(straight < 255 ? straight : 255);
}
} // namespace

void resizeBilinear(const Image& src, int dstWidth, int dstHeight, Image& dst)
{
    if (!src.isValid() || dstWidth <= 0 || dstHeight <= 0)
    {
        dst = {};
        return;
    }

    auto* out = dst.prepareForOverwrite(dstWidth, dstHeight);
    esimd::resizeBilinear(
        src.pixels().data(), src.width(), src.height(), out, dstWidth, dstHeight);
}

Image resizeBilinear(const Image& src, int dstWidth, int dstHeight)
{
    auto dst = Image {};
    resizeBilinear(src, dstWidth, dstHeight, dst);
    return dst;
}

Image warpAffineInverse(const Image& src,
                        const Affine2x3& inverse,
                        int dstWidth,
                        int dstHeight)
{
    if (!src.isValid() || dstWidth <= 0 || dstHeight <= 0)
        return {};

    auto outData = ImageData(dstWidth * dstHeight * 4);
    esimd::warpAffineInverse(src.pixels().data(),
                             src.width(),
                             src.height(),
                             inverse.m,
                             outData.data(),
                             dstWidth,
                             dstHeight);
    return {dstWidth, dstHeight, std::move(outData)};
}

void mirroredCrop(const Image& src, int x, int y, int width, int height, Image& dst)
{
    if (!src.isValid() || width <= 0 || height <= 0 || x < 0 || y < 0
        || x + width > src.width() || y + height > src.height())
    {
        dst = {};
        return;
    }

    auto* out = dst.prepareForOverwrite(width, height);
    esimd::mirroredCrop(src.pixels().data(), src.width(), x, y, width, height, out);
}

Image mirroredCrop(const Image& src, int x, int y, int width, int height)
{
    auto dst = Image {};
    mirroredCrop(src, x, y, width, height, dst);
    return dst;
}

void unpremultiplyRgba8(std::uint8_t* rgba, std::size_t pixelCount)
{
    for (auto* pixel = rgba; pixel != rgba + pixelCount * 4; pixel += 4)
    {
        auto alpha = pixel[3];

        if (alpha == 255)
            continue;

        auto reciprocal = alphaReciprocals[alpha];

        for (auto channel = 0; channel < 3; ++channel)
            pixel[channel] =
                unpremultiplyByReciprocal(pixel[channel], alpha, reciprocal);
    }
}

Image imageFromPremultipliedBgra(const std::uint8_t* bgra,
                                 int width,
                                 int height,
                                 std::size_t stride)
{
    if (bgra == nullptr || !isValidImageSize(width, height)
        || stride < static_cast<std::size_t>(width) * 4)
        return {};

    auto image = Image {};
    auto* rgba = image.prepareForOverwrite(width, height);

    if (rgba == nullptr)
        return {};

    for (auto y = 0; y < height; ++y)
    {
        const auto* source = bgra + static_cast<std::size_t>(y) * stride;
        auto* target = rgba + static_cast<std::size_t>(y) * width * 4;

        esimd::swapRedBlue(source, target, width);
        unpremultiplyRgba8(target, static_cast<std::size_t>(width));
    }

    return image;
}

} // namespace eacp::Graphics
