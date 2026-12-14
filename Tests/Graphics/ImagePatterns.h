#pragma once

#include "Common.h"

namespace ImagePatterns
{
using eacp::Graphics::Image;
using eacp::Graphics::ImageData;

inline Image
    imageFromBytes(int width, int height, std::initializer_list<std::uint8_t> rgba)
{
    return Image(width, height, ImageData(rgba));
}

// Deterministic, fully opaque RGBA pattern. Opaque alpha keeps the PNG
// round-trip byte-exact (no premultiplied-alpha precision loss).
inline Image makeOpaquePattern(int width, int height)
{
    auto rgba = ImageData {};
    rgba.reserve(width * height * 4);
    for (auto y = 0; y < height; ++y)
    {
        for (auto x = 0; x < width; ++x)
        {
            rgba.add(static_cast<std::uint8_t>(x * 7 + 1));
            rgba.add(static_cast<std::uint8_t>(y * 11 + 2));
            rgba.add(static_cast<std::uint8_t>((x + y) * 5 + 3));
            rgba.add(static_cast<std::uint8_t>(255));
        }
    }
    return Image(width, height, std::move(rgba));
}

// Deterministic pattern with varying (non-opaque) alpha. Exercises the
// straight-alpha decode path, which must not quantize through a
// premultiplied bitmap context.
inline Image makeTranslucentPattern(int width, int height)
{
    auto rgba = ImageData {};
    rgba.reserve(width * height * 4);
    for (auto y = 0; y < height; ++y)
    {
        for (auto x = 0; x < width; ++x)
        {
            rgba.add(static_cast<std::uint8_t>(200 - x * 9));
            rgba.add(static_cast<std::uint8_t>(40 + y * 13));
            rgba.add(static_cast<std::uint8_t>(50 + (x + y) * 6));
            rgba.add(static_cast<std::uint8_t>(16 + x * 17 + y * 3));
        }
    }
    return Image(width, height, std::move(rgba));
}

// The APP1 segment a camera writes: "Exif\0\0", then a TIFF block in either
// byte order whose IFD0 holds an ImageWidth entry (so a reader has to walk
// past one) and the Orientation tag.
inline ImageData exifOrientationSegment(int orientation, bool bigEndian = true)
{
    auto bytes = ImageData {};
    auto u16 = [&](int value)
    {
        auto high = static_cast<std::uint8_t>(value >> 8 & 0xFF);
        auto low = static_cast<std::uint8_t>(value & 0xFF);
        bytes.add(bigEndian ? high : low);
        bytes.add(bigEndian ? low : high);
    };
    auto u32 = [&](int value)
    {
        u16(bigEndian ? value >> 16 : value & 0xFFFF);
        u16(bigEndian ? value & 0xFFFF : value >> 16);
    };
    auto entry = [&](int tag, int value)
    {
        u16(tag);
        u16(3); // SHORT
        u32(1); // one of them
        u16(value);
        u16(0);
    };

    bytes.add({0xFF, 0xE1, 0x00, 46}); // APP1, length 46
    bytes.add({'E', 'x', 'i', 'f', 0, 0});
    bytes.add(bigEndian ? std::uint8_t {'M'} : std::uint8_t {'I'});
    bytes.add(bigEndian ? std::uint8_t {'M'} : std::uint8_t {'I'});
    u16(42);
    u32(8); // IFD0 right after the header
    u16(2); // entries
    entry(0x0100, 32); // ImageWidth
    entry(0x0112, orientation);
    u32(0); // no next IFD
    return bytes;
}

// A JPEG's bytes with an EXIF Orientation segment put right after its SOI.
inline ImageData withExifOrientation(const ImageData& jpeg,
                                     int orientation,
                                     bool bigEndian = true)
{
    auto bytes = ImageData {};
    bytes.add(jpeg[0]);
    bytes.add(jpeg[1]);
    for (auto byte: exifOrientationSegment(orientation, bigEndian))
        bytes.add(byte);
    for (auto i = 2; i < jpeg.size(); ++i)
        bytes.add(jpeg[i]);
    return bytes;
}
} // namespace ImagePatterns
