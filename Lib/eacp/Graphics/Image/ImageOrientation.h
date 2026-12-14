#pragma once

#include <cstdint>

// How a photo's stored pixels relate to the way it is meant to be seen: the
// EXIF/TIFF Orientation tag (1-8). Cameras, phones above all, store pixels in
// sensor orientation and record the turn (and mirror, for a front camera) a
// viewer has to apply. Image::decode and Image::load apply it by default, so
// their pixels are upright; these are the parts for doing it by hand.
namespace eacp::Graphics
{

class Image;

// Named for the transform that makes the stored pixels upright, with the
// EXIF value as the enumerator. Rotations are clockwise.
enum class ImageOrientation
{
    normal = 1, // stored upright
    mirrorHorizontal = 2,
    rotate180 = 3,
    mirrorVertical = 4,
    transpose = 5, // mirror horizontally, then rotate 270 (90 anticlockwise)
    rotate90 = 6, // an iPhone photo taken in portrait with the back camera
    transverse = 7, // mirror horizontally, then rotate 90
    rotate270 = 8
};

// The orientation as an EXIF value, 1 to 8, normal for anything else.
ImageOrientation imageOrientationFromExif(int value);

// True for the four orientations that swap width and height.
bool swapsDimensions(ImageOrientation orientation);

// The Orientation tag of a JPEG's EXIF (APP1) block, read in portable C++
// without decoding the image. normal when the bytes are not a JPEG, carry no
// EXIF or no Orientation tag, or are malformed.
ImageOrientation readJpegOrientation(const std::uint8_t* data, int size);

// The upright image for pixels stored in the given orientation: width and
// height swap for transpose, rotate90, transverse and rotate270. Exact (a
// pixel permutation, no resampling). An invalid image stays invalid.
Image applyOrientation(const Image& image, ImageOrientation orientation);

} // namespace eacp::Graphics
