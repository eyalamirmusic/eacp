#include "Common.h"
#include "ImagePatterns.h"

#include <initializer_list>

using namespace nano;
using eacp::Graphics::applyOrientation;
using eacp::Graphics::Image;
using eacp::Graphics::ImageData;
using eacp::Graphics::ImageOrientation;
using eacp::Graphics::readJpegOrientation;
using ImagePatterns::exifOrientationSegment;

namespace ImageOrientationTests
{

// 2x3, each pixel's red channel its 1-based index in reading order:
//   1 2
//   3 4
//   5 6
Image numberedImage()
{
    auto rgba = ImageData {};
    for (auto i = 1; i <= 6; ++i)
        rgba.add({static_cast<std::uint8_t>(i), 0, 0, 255});
    return Image(2, 3, std::move(rgba));
}

// Whether the image is width x height with these red values in reading order.
bool hasLayout(const Image& image,
               int width,
               int height,
               std::initializer_list<int> reds)
{
    if (image.width() != width || image.height() != height)
        return false;

    auto i = 0;
    for (auto red: reds)
    {
        if (image.pixels()[i * 4] != red)
            return false;
        ++i;
    }

    return true;
}

// A JPEG stream that is only markers: SOI, an APP0 (JFIF) to walk past, the
// given segment, then EOI.
ImageData markerOnlyJpeg(const ImageData& segment)
{
    auto bytes = ImageData {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x04, 0x00, 0x00};
    for (auto byte: segment)
        bytes.add(byte);
    bytes.add({0xFF, 0xD9});
    return bytes;
}

ImageOrientation orientationOf(const ImageData& bytes)
{
    return readJpegOrientation(bytes.data(), bytes.size());
}
} // namespace ImageOrientationTests

using ImageOrientationTests::hasLayout;
using ImageOrientationTests::markerOnlyJpeg;
using ImageOrientationTests::numberedImage;
using ImageOrientationTests::orientationOf;

auto tOrientationLayouts = test("ImageOrientation/applyMovesEveryPixel") = []
{
    auto image = numberedImage();

    check(hasLayout(applyOrientation(image, ImageOrientation::normal),
                    2,
                    3,
                    {1, 2, 3, 4, 5, 6}));
    check(hasLayout(applyOrientation(image, ImageOrientation::mirrorHorizontal),
                    2,
                    3,
                    {2, 1, 4, 3, 6, 5}));
    check(hasLayout(applyOrientation(image, ImageOrientation::rotate180),
                    2,
                    3,
                    {6, 5, 4, 3, 2, 1}));
    check(hasLayout(applyOrientation(image, ImageOrientation::mirrorVertical),
                    2,
                    3,
                    {5, 6, 3, 4, 1, 2}));
    check(hasLayout(applyOrientation(image, ImageOrientation::transpose),
                    3,
                    2,
                    {1, 3, 5, 2, 4, 6}));
    check(hasLayout(applyOrientation(image, ImageOrientation::rotate90),
                    3,
                    2,
                    {5, 3, 1, 6, 4, 2}));
    check(hasLayout(applyOrientation(image, ImageOrientation::transverse),
                    3,
                    2,
                    {6, 4, 2, 5, 3, 1}));
    check(hasLayout(applyOrientation(image, ImageOrientation::rotate270),
                    3,
                    2,
                    {2, 4, 6, 1, 3, 5}));
};

auto tOrientationNormalShares =
    test("ImageOrientation/normalReturnsTheSameBuffer") = []
{
    auto image = numberedImage();
    auto oriented = applyOrientation(image, ImageOrientation::normal);
    check(oriented.pixelBuffer().lock() == image.pixelBuffer().lock());
};

auto tOrientationInvalidStays =
    test("ImageOrientation/invalidImageStaysInvalid") = []
{ check(!applyOrientation(Image {}, ImageOrientation::rotate90)); };

auto tOrientationFromExif = test("ImageOrientation/fromExifValue") = []
{
    for (auto value = 1; value <= 8; ++value)
        check(static_cast<int>(eacp::Graphics::imageOrientationFromExif(value))
              == value);

    check(eacp::Graphics::imageOrientationFromExif(0) == ImageOrientation::normal);
    check(eacp::Graphics::imageOrientationFromExif(9) == ImageOrientation::normal);
};

auto tOrientationReadsBothByteOrders =
    test("ImageOrientation/readsEveryValueInBothByteOrders") = []
{
    for (auto bigEndian: {true, false})
        for (auto value = 1; value <= 8; ++value)
        {
            auto bytes = markerOnlyJpeg(exifOrientationSegment(value, bigEndian));
            check(static_cast<int>(orientationOf(bytes)) == value);
        }
};

auto tOrientationAbsentIsNormal = test("ImageOrientation/noExifIsNormal") = []
{
    check(orientationOf(markerOnlyJpeg({})) == ImageOrientation::normal);
    check(readJpegOrientation(nullptr, 0) == ImageOrientation::normal);

    // A PNG signature is not a JPEG.
    auto png = ImageData {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    check(orientationOf(png) == ImageOrientation::normal);
};

auto tOrientationOutOfRangeIsNormal =
    test("ImageOrientation/outOfRangeIsNormal") = []
{
    check(orientationOf(markerOnlyJpeg(exifOrientationSegment(0)))
          == ImageOrientation::normal);
    check(orientationOf(markerOnlyJpeg(exifOrientationSegment(9)))
          == ImageOrientation::normal);
};

auto tOrientationTruncatedIsNormal = test("ImageOrientation/truncatedIsNormal") = []
{
    auto whole = markerOnlyJpeg(exifOrientationSegment(6));
    check(orientationOf(whole) == ImageOrientation::rotate90);

    // Every prefix that cuts into the EXIF segment reads as no orientation,
    // and none reads past its end.
    for (auto size = 0; size < whole.size() - 2; ++size)
        check(readJpegOrientation(whole.data(), size) == ImageOrientation::normal);
};

auto tOrientationAfterScanIgnored =
    test("ImageOrientation/segmentAfterStartOfScanIsIgnored") = []
{
    auto bytes = ImageData {0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x02};
    for (auto byte: exifOrientationSegment(6))
        bytes.add(byte);
    check(orientationOf(bytes) == ImageOrientation::normal);
};
