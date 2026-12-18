#pragma once

#include <eacp/Core/Maths/Maths.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/Graphics/Image/ImageOps.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <utility>

namespace eacp::Testing
{
inline bool isRed(const eacp::Graphics::Color& c)
{
    return c.r > 0.5f && c.g < 0.5f && c.b < 0.5f;
}

inline bool isGreen(const eacp::Graphics::Color& c)
{
    return c.g > 0.5f && c.r < 0.5f && c.b < 0.5f;
}

inline bool isBlue(const eacp::Graphics::Color& c)
{
    return c.b > 0.5f && c.r < 0.5f && c.g < 0.5f;
}

inline bool isBlack(const eacp::Graphics::Color& c)
{
    return c.r < 0.5f && c.g < 0.5f && c.b < 0.5f;
}

inline bool isOpaque(const eacp::Graphics::Color& c)
{
    return c.a > 0.9f;
}

inline bool isClear(const eacp::Graphics::Color& c)
{
    return c.a < 0.1f;
}

// Alpha is ignored.
inline bool isNearColor(const eacp::Graphics::Color& actual,
                        const eacp::Graphics::Color& expected,
                        float allowed = 0.02f)
{
    using eacp::Maths::nearlyEqual;

    return nearlyEqual(actual.r, expected.r, allowed)
           && nearlyEqual(actual.g, expected.g, allowed)
           && nearlyEqual(actual.b, expected.b, allowed);
}

inline bool isOpaqueNear(const eacp::Graphics::Color& actual,
                         const eacp::Graphics::Color& expected,
                         float allowed = 0.02f)
{
    return isOpaque(actual) && isNearColor(actual, expected, allowed);
}

inline int byteDistance(float channel, int byte)
{
    return std::abs((int) eacp::Graphics::unitToByte(channel) - byte);
}

// tolerance is in 8-bit steps; alpha is ignored.
inline bool isNearRgb8(
    const eacp::Graphics::Color& actual, int r, int g, int b, int tolerance)
{
    return byteDistance(actual.r, r) <= tolerance
           && byteDistance(actual.g, g) <= tolerance
           && byteDistance(actual.b, b) <= tolerance;
}

// tolerance is in 8-bit steps, per channel.
inline bool texelsNear(std::uint32_t a, std::uint32_t b, int tolerance = 2)
{
    for (auto shift = 0; shift < 32; shift += 8)
    {
        auto first = (int) ((a >> shift) & 0xffu);
        auto second = (int) ((b >> shift) & 0xffu);

        if (std::abs(first - second) > tolerance)
            return false;
    }

    return true;
}

template <typename Predicate>
int countPixels(const eacp::Graphics::Image& image, Predicate&& matches)
{
    auto total = 0;

    for (auto y = 0; y < image.height(); ++y)
        for (auto x = 0; x < image.width(); ++x)
            if (matches(image.at(x, y)))
                ++total;

    return total;
}

// Accepts the name of an overloaded predicate such as isGreen.
inline int countPixels(const eacp::Graphics::Image& image,
                       bool (*matches)(const eacp::Graphics::Color&))
{
    return countPixels<bool (*)(const eacp::Graphics::Color&)>(image,
                                                               std::move(matches));
}

// In 8-bit steps, over all four channels; the images must be one size.
inline int largestDifference(const eacp::Graphics::Image& a,
                             const eacp::Graphics::Image& b)
{
    auto largest = 0;

    for (auto y = 0; y < a.height(); ++y)
    {
        for (auto x = 0; x < a.width(); ++x)
        {
            auto p = a.at(x, y);
            auto q = b.at(x, y);

            for (auto difference: {p.r - q.r, p.g - q.g, p.b - q.b, p.a - q.a})
                largest = std::max(largest,
                                   (int) std::lround(std::abs(difference) * 255.f));
        }
    }

    return largest;
}

// False for invalid images or a size mismatch.
inline bool imagesNear(const eacp::Graphics::Image& a,
                       const eacp::Graphics::Image& b,
                       float allowed)
{
    if (!a.isValid() || !b.isValid() || a.width() != b.width()
        || a.height() != b.height())
        return false;

    for (auto y = 0; y < a.height(); ++y)
        for (auto x = 0; x < a.width(); ++x)
            if (!isNearColor(a.at(x, y), b.at(x, y), allowed))
                return false;

    return true;
}
} // namespace eacp::Testing
