#pragma once

#include <cstdint>

namespace eacp::Graphics
{

class Image;

// The EXIF Orientation value, named for the clockwise transform that makes the
// stored pixels upright.
enum class ImageOrientation
{
    normal = 1,
    mirrorHorizontal = 2,
    rotate180 = 3,
    mirrorVertical = 4,
    transpose = 5, // mirror horizontally, then rotate 270
    rotate90 = 6,
    transverse = 7, // mirror horizontally, then rotate 90
    rotate270 = 8
};

// normal for anything outside 1 to 8.
ImageOrientation imageOrientationFromExif(int value);

bool swapsDimensions(ImageOrientation orientation);

// Without decoding; normal for malformed input or no Orientation tag.
ImageOrientation readJpegOrientation(const std::uint8_t* data, int size);

// Exact, no resampling. An invalid image stays invalid.
Image applyOrientation(const Image& image, ImageOrientation orientation);

} // namespace eacp::Graphics
