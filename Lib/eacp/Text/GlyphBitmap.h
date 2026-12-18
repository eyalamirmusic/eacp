#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>

namespace eacp::Text
{
enum class GlyphFormat : std::uint8_t
{
    // One byte of coverage per pixel.
    Mask,

    // RGBA, straight alpha; never tinted.
    Color
};

constexpr int bytesPerPixel(GlyphFormat format)
{
    return format == GlyphFormat::Color ? 4 : 1;
}

// Every measurement is in device pixels.
struct GlyphBitmap
{
    Vector<std::uint8_t> pixels;

    int width = 0;
    int height = 0;
    GlyphFormat format = GlyphFormat::Mask;

    // Left edge from the pen.
    float bearingX = 0.f;

    // Top edge from the baseline, positive upwards.
    float bearingY = 0.f;

    float advance = 0.f;

    // False when no face had the glyph; a space is valid and empty.
    bool valid = false;

    constexpr bool isEmpty() const { return width <= 0 || height <= 0; }

    constexpr int bytesPerRow() const { return width * bytesPerPixel(format); }
};
} // namespace eacp::Text
