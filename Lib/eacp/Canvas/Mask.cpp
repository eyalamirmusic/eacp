#include "Mask.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace eacp::Canvas
{
std::size_t bitmapPixelCount(int width, int height)
{
    auto count = (std::int64_t) width * height;

    if (width < 0 || height < 0 || count > std::numeric_limits<int>::max())
        throw std::length_error("eacp-canvas: a bitmap side below 0 or more than "
                                "2^31 - 1 pixels");

    return (std::size_t) count;
}

Mask::Mask(int widthToUse, int heightToUse, std::uint8_t value)
    : width(widthToUse)
    , height(heightToUse)
{
    pixels.resize(bitmapPixelCount(width, height), value);
}

std::uint8_t Mask::at(int x, int rowFromTop) const
{
    return pixels[rowFromTop * width + x];
}

std::uint8_t& Mask::at(int x, int rowFromTop)
{
    return pixels[rowFromTop * width + x];
}

PixelBox intersectBoxes(const PixelBox& a, const PixelBox& b)
{
    auto box = PixelBox {std::max(a.left, b.left),
                         std::max(a.top, b.top),
                         std::min(a.right, b.right),
                         std::min(a.bottom, b.bottom)};

    if (box.left >= box.right || box.top >= box.bottom)
        return {};

    return box;
}

std::uint8_t multiply255(int a, int b)
{
    return (std::uint8_t) ((a * b + 127) / 255);
}

void multiply(Mask& target, const Mask& other)
{
    for (auto i = 0; i < target.pixels.size(); ++i)
        target.pixels[i] = multiply255(target.pixels[i], other.pixels[i]);
}

void compositeOver(Mask& target, const Mask& source)
{
    for (auto i = 0; i < target.pixels.size(); ++i)
    {
        int src = source.pixels[i];
        int dst = target.pixels[i];
        target.pixels[i] = (std::uint8_t) (src + dst * (255 - src) / 255);
    }
}
} // namespace eacp::Canvas
