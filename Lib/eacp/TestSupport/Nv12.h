#pragma once

#include "Pixels.h"

#include <eacp/Core/Utils/Common.h>

namespace eacp::Testing
{
struct Nv12Sample
{
    std::uint8_t luma = 0;
    std::uint8_t cb = 128;
    std::uint8_t cr = 128;
};

struct Rgb8
{
    int r = 0;
    int g = 0;
    int b = 0;
};

struct Nv12Color
{
    bool bt709 = false;
    bool fullRange = false;
    Nv12Sample sample;
    Rgb8 expected;
};

inline constexpr Nv12Color knownNv12Colors[] = {
    {false, true, {0, 128, 128}, {0, 0, 0}},
    {false, true, {255, 128, 128}, {255, 255, 255}},
    {false, true, {76, 85, 255}, {254, 0, 0}},
    {false, false, {16, 128, 128}, {0, 0, 0}},
    {false, false, {235, 128, 128}, {255, 255, 255}},
    {false, false, {81, 90, 240}, {254, 0, 0}},
    {true, true, {0, 128, 128}, {0, 0, 0}},
    {true, true, {255, 128, 128}, {255, 255, 255}},
    {true, true, {18, 255, 116}, {0, 0, 254}},
    {true, false, {16, 128, 128}, {0, 0, 0}},
    {true, false, {235, 128, 128}, {255, 255, 255}},
    {true, false, {32, 240, 118}, {1, 0, 255}},
};

inline std::uint8_t* chromaPair(eacp::Vector<std::uint8_t>& nv12,
                                int height,
                                int bytesPerRow,
                                int pairX,
                                int pairY)
{
    return nv12.data() + (height + pairY) * bytesPerRow + pairX * 2;
}

// Holds exactly height + height / 2 rows, with bright bytes in the row padding.
inline eacp::Vector<std::uint8_t>
    solidNv12(int width, int height, int bytesPerRow, const Nv12Sample& sample)
{
    constexpr auto paddingByte = std::uint8_t {0xEE};

    auto nv12 = eacp::Vector<std::uint8_t> {};
    nv12.resize(bytesPerRow * (height + height / 2), paddingByte);

    for (auto y = 0; y < height; ++y)
        std::fill_n(nv12.data() + y * bytesPerRow, width, sample.luma);

    for (auto y = 0; y < height / 2; ++y)
    {
        for (auto x = 0; x < width / 2; ++x)
        {
            auto* pair = chromaPair(nv12, height, bytesPerRow, x, y);
            pair[0] = sample.cb;
            pair[1] = sample.cr;
        }
    }

    return nv12;
}

// tolerance is in 8-bit steps; alpha must be opaque.
inline bool isSolidRgb8(const eacp::Graphics::Image& image,
                        int width,
                        int height,
                        const Rgb8& color,
                        int tolerance = 1)
{
    auto matches = [&](const eacp::Graphics::Color& actual)
    {
        return byteDistance(actual.a, 255) == 0
               && isNearRgb8(actual, color.r, color.g, color.b, tolerance);
    };

    return image.width() == width && image.height() == height
           && countPixels(image, matches) == width * height;
}
} // namespace eacp::Testing
