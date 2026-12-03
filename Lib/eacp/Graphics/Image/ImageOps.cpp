#include "ImageOps.h"

#include <ESIMD/ESIMD.h>

namespace eacp::Graphics
{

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

        pixel[0] = unpremultiplyChannel(pixel[0], alpha);
        pixel[1] = unpremultiplyChannel(pixel[1], alpha);
        pixel[2] = unpremultiplyChannel(pixel[2], alpha);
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

        for (auto x = 0; x < width; ++x, source += 4, target += 4)
        {
            auto alpha = source[3];
            target[0] = unpremultiplyChannel(source[2], alpha);
            target[1] = unpremultiplyChannel(source[1], alpha);
            target[2] = unpremultiplyChannel(source[0], alpha);
            target[3] = alpha;
        }
    }

    return image;
}

} // namespace eacp::Graphics
