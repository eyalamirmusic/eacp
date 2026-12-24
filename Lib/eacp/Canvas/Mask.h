#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>

namespace eacp::Canvas
{
// width x height, throwing std::length_error for a side below 0 or more than
// 2^31 - 1 pixels in all.
std::size_t bitmapPixelCount(int width, int height);

// 8-bit coverage, one byte a pixel, rows stored from the top of the bitmap.
struct Mask
{
    Mask() = default;
    Mask(int widthToUse, int heightToUse, std::uint8_t value = 0);

    std::uint8_t at(int x, int rowFromTop) const;
    std::uint8_t& at(int x, int rowFromTop);

    int width = 0;
    int height = 0;
    Vector<std::uint8_t> pixels;
};

// a * b / 255, rounded to nearest.
std::uint8_t multiply255(int a, int b);

// Each pixel of target times the matching pixel of other, by multiply255.
void multiply(Mask& target, const Mask& other);

// Source-over in alpha alone: src + floor(dst * (255 - src) / 255).
void compositeOver(Mask& target, const Mask& source);
} // namespace eacp::Canvas
