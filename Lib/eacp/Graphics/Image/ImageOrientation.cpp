#include "ImageOrientation.h"
#include "Image.h"

#include <cstring>

namespace eacp::Graphics
{

namespace
{
constexpr auto exifOrientationTag = 0x0112;
constexpr auto tiffShortType = 3;

// A bounds-checked view over a TIFF block, in its declared byte order.
struct TiffReader
{
    const std::uint8_t* data = nullptr;
    int size = 0;
    bool bigEndian = false;

    bool has(int offset, int count) const
    {
        return offset >= 0 && count >= 0 && offset <= size - count;
    }

    int u16(int offset) const
    {
        auto first = data[offset];
        auto second = data[offset + 1];
        return bigEndian ? (first << 8 | second) : (second << 8 | first);
    }

    std::uint32_t u32(int offset) const
    {
        auto first = static_cast<std::uint32_t>(u16(offset));
        auto second = static_cast<std::uint32_t>(u16(offset + 2));
        return bigEndian ? (first << 16 | second) : (second << 16 | first);
    }
};

// The Orientation entry of IFD0 in a TIFF block ("II*\0" or "MM\0*").
ImageOrientation orientationFromTiff(const std::uint8_t* data, int size)
{
    if (size < 8)
        return ImageOrientation::normal;

    auto tiff = TiffReader {data, size};
    if (data[0] == 'M' && data[1] == 'M')
        tiff.bigEndian = true;
    else if (data[0] != 'I' || data[1] != 'I')
        return ImageOrientation::normal;

    if (tiff.u16(2) != 42)
        return ImageOrientation::normal;

    auto ifd = tiff.u32(4);
    if (ifd > static_cast<std::uint32_t>(size))
        return ImageOrientation::normal;

    auto ifdOffset = static_cast<int>(ifd);
    if (!tiff.has(ifdOffset, 2))
        return ImageOrientation::normal;

    auto entries = tiff.u16(ifdOffset);
    for (auto i = 0; i < entries; ++i)
    {
        auto entry = ifdOffset + 2 + i * 12;
        if (!tiff.has(entry, 12))
            break;

        if (tiff.u16(entry) != exifOrientationTag)
            continue;

        if (tiff.u16(entry + 2) != tiffShortType || tiff.u32(entry + 4) != 1)
            return ImageOrientation::normal;

        // A single SHORT sits in the first two bytes of the value field.
        return imageOrientationFromExif(tiff.u16(entry + 8));
    }

    return ImageOrientation::normal;
}

bool isExifHeader(const std::uint8_t* data, int size)
{
    return size >= 6 && std::memcmp(data, "Exif\0\0", 6) == 0;
}

// Copies one RGBA pixel, as four bytes.
void copyPixel(const std::uint8_t* from, std::uint8_t* to)
{
    std::memcpy(to, from, 4);
}
} // namespace

ImageOrientation imageOrientationFromExif(int value)
{
    if (value < 1 || value > 8)
        return ImageOrientation::normal;

    return static_cast<ImageOrientation>(value);
}

bool swapsDimensions(ImageOrientation orientation)
{
    return static_cast<int>(orientation) >= 5;
}

ImageOrientation readJpegOrientation(const std::uint8_t* data, int size)
{
    if (data == nullptr || size < 4 || data[0] != 0xFF || data[1] != 0xD8)
        return ImageOrientation::normal;

    auto pos = 2;
    while (pos + 4 <= size)
    {
        if (data[pos] != 0xFF)
            return ImageOrientation::normal;

        auto marker = data[pos + 1];

        // Fill bytes before a marker.
        if (marker == 0xFF)
        {
            ++pos;
            continue;
        }

        // Markers without a length: TEM and RST0-7.
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
        {
            pos += 2;
            continue;
        }

        // Start of scan or end of image: the metadata is behind us.
        if (marker == 0xDA || marker == 0xD9)
            return ImageOrientation::normal;

        auto length = data[pos + 2] << 8 | data[pos + 3];
        if (length < 2 || length > size - pos - 2)
            return ImageOrientation::normal;

        auto* payload = data + pos + 4;
        auto payloadSize = length - 2;

        if (marker == 0xE1 && isExifHeader(payload, payloadSize))
            return orientationFromTiff(payload + 6, payloadSize - 6);

        pos += 2 + length;
    }

    return ImageOrientation::normal;
}

Image applyOrientation(const Image& image, ImageOrientation orientation)
{
    if (!image.isValid() || orientation == ImageOrientation::normal)
        return image;

    auto width = image.width();
    auto height = image.height();
    auto swap = swapsDimensions(orientation);
    auto outWidth = swap ? height : width;
    auto outHeight = swap ? width : height;

    const auto* src = image.pixels().data();
    auto out = ImageData(outWidth * outHeight * 4);
    auto* dst = out.data();

    // Each destination pixel (x, y) reads the source pixel the orientation
    // puts there.
    auto sourceOf = [&](int x, int y) -> int
    {
        switch (orientation)
        {
            case ImageOrientation::mirrorHorizontal:
                return y * width + (width - 1 - x);
            case ImageOrientation::rotate180:
                return (height - 1 - y) * width + (width - 1 - x);
            case ImageOrientation::mirrorVertical:
                return (height - 1 - y) * width + x;
            case ImageOrientation::transpose:
                return x * width + y;
            case ImageOrientation::rotate90:
                return (height - 1 - x) * width + y;
            case ImageOrientation::transverse:
                return (height - 1 - x) * width + (width - 1 - y);
            case ImageOrientation::rotate270:
                return x * width + (width - 1 - y);
            case ImageOrientation::normal:
                break;
        }

        return y * width + x;
    };

    for (auto y = 0; y < outHeight; ++y)
        for (auto x = 0; x < outWidth; ++x)
            copyPixel(src + sourceOf(x, y) * 4, dst + (y * outWidth + x) * 4);

    return {outWidth, outHeight, std::move(out)};
}

} // namespace eacp::Graphics
