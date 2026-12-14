#include "ImagePatterns.h"

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/TemporaryFile.h>

using namespace nano;
using eacp::Graphics::Image;
using eacp::Graphics::ImageFormat;
using ImagePatterns::makeOpaquePattern;
using ImagePatterns::makeTranslucentPattern;

auto tPngRoundTripLossless = test("Image/pngRoundTripIsLossless") = []
{
    auto original = makeOpaquePattern(8, 5);

    auto png = original.toPng();
    check(!png.empty());

    auto error = std::string {};
    auto decoded = Image::decode(png, &error);
    check(static_cast<bool>(decoded));
    check(error.empty());
    check(decoded == original);
};

auto tPngRoundTripPreservesAlpha = test("Image/pngRoundTripPreservesAlpha") = []
{
    auto original = makeTranslucentPattern(9, 7);

    auto decoded = Image::decode(original.toPng());
    check(static_cast<bool>(decoded));
    // PNG is lossless and decode must keep straight (non-premultiplied)
    // alpha, so the bytes survive exactly even for partially transparent
    // pixels.
    check(decoded == original);
};

auto tEncodeFormatDetected = test("Image/decodeAutoDetectsPngAndJpeg") = []
{
    auto image = makeOpaquePattern(6, 6);

    auto png = image.encode(ImageFormat::png);
    auto jpeg = image.encode(ImageFormat::jpeg, 0.85f);

    auto fromPng = Image::decode(png);
    auto fromJpeg = Image::decode(jpeg);

    check(static_cast<bool>(fromPng));
    check(static_cast<bool>(fromJpeg));
    check(fromPng.width() == 6 && fromPng.height() == 6);
    check(fromJpeg.width() == 6 && fromJpeg.height() == 6);
};

auto tJpegPreservesDimensions = test("Image/jpegRoundTripPreservesDimensions") = []
{
    auto original = makeOpaquePattern(16, 9);

    auto decoded = Image::decode(original.toJpeg(0.9f));
    check(static_cast<bool>(decoded));
    check(decoded.isValid());
    check(decoded.width() == 16);
    check(decoded.height() == 9);
};

auto tSaveLoadPngRoundTrips = test("Image/saveAndLoadPngRoundTrips") = []
{
    auto original = makeOpaquePattern(10, 4);
    const auto temporary = eacp::TemporaryFile {".png"};
    const auto& path = temporary.path();

    original.save(path);
    check(eacp::Files::exists(path));

    auto loaded = Image::load(path);
    check(static_cast<bool>(loaded));
    check(loaded == original);
};

auto tSaveInfersJpegFromExtension = test("Image/saveInfersJpegFromExtension") = []
{
    auto original = makeOpaquePattern(12, 8);
    const auto temporary = eacp::TemporaryFile {".jpg"};
    const auto& path = temporary.path();

    original.save(path);
    check(eacp::Files::exists(path));

    auto loaded = Image::load(path);
    check(static_cast<bool>(loaded));
    check(loaded.width() == 12 && loaded.height() == 8);
};

namespace ImageCodecOrientation
{
using eacp::Graphics::ImageData;

enum Quadrant
{
    red,
    green,
    blue,
    white
};

// 32x64 in four flat 16x32 quadrants -- red, green on top, blue, white below
// -- aligned to JPEG's blocks so the colours survive compression.
Image quadrants()
{
    auto image = Image(32, 64);
    for (auto y = 0; y < 64; ++y)
        for (auto x = 0; x < 32; ++x)
        {
            auto right = x >= 16;
            auto bottom = y >= 32;
            auto color = bottom ? (right ? eacp::Graphics::Color {1.f, 1.f, 1.f}
                                         : eacp::Graphics::Color {0.f, 0.f, 1.f})
                                : (right ? eacp::Graphics::Color {0.f, 1.f, 0.f}
                                         : eacp::Graphics::Color {1.f, 0.f, 0.f});
            image.set(x, y, color);
        }
    return image;
}

// The quadrant colour nearest the pixel at the centre of the given quarter
// of the image.
Quadrant quadrantAt(const Image& image, int column, int row)
{
    auto color = image.at(image.width() / 4 + column * image.width() / 2,
                          image.height() / 4 + row * image.height() / 2);
    if (color.r > 0.5f && color.g > 0.5f)
        return white;
    if (color.r > 0.5f)
        return red;
    if (color.g > 0.5f)
        return green;
    return blue;
}

// Whether the image's quarters read top-left, top-right, bottom-left,
// bottom-right as given.
bool quartersAre(
    const Image& image, Quadrant tl, Quadrant tr, Quadrant bl, Quadrant br)
{
    return quadrantAt(image, 0, 0) == tl && quadrantAt(image, 1, 0) == tr
           && quadrantAt(image, 0, 1) == bl && quadrantAt(image, 1, 1) == br;
}

ImageData taggedJpeg(int orientation, bool bigEndian = true)
{
    return ImagePatterns::withExifOrientation(
        quadrants().toJpeg(0.95f), orientation, bigEndian);
}
} // namespace ImageCodecOrientation

using ImageCodecOrientation::quartersAre;
using ImageCodecOrientation::taggedJpeg;

auto tDecodeRotate90Upright = test("Image/decodeTurnsAnExifRotate90Upright") = []
{
    // An iPhone portrait photo: stored sideways, tagged 6.
    auto bytes = taggedJpeg(6);
    check(Image::readOrientation(bytes)
          == eacp::Graphics::ImageOrientation::rotate90);

    auto image = Image::decode(bytes);
    check(image.width() == 64 && image.height() == 32);

    using namespace ImageCodecOrientation;
    check(quartersAre(image, blue, red, white, green));
};

auto tDecodeRotate270Upright = test("Image/decodeTurnsAnExifRotate270Upright") = []
{
    auto image = Image::decode(taggedJpeg(8, false));
    check(image.width() == 64 && image.height() == 32);

    using namespace ImageCodecOrientation;
    check(quartersAre(image, green, white, red, blue));
};

auto tDecodeMirrorUpright = test("Image/decodeUndoesAnExifMirror") = []
{
    auto image = Image::decode(taggedJpeg(2));
    check(image.width() == 32 && image.height() == 64);

    using namespace ImageCodecOrientation;
    check(quartersAre(image, green, red, white, blue));
};

auto tDecodeEveryOrientationMatches =
    test("Image/decodeOfEveryExifOrientationMatchesApplyOrientation") = []
{
    auto stored = Image::decode(taggedJpeg(1));

    for (auto value = 1; value <= 8; ++value)
    {
        auto orientation = eacp::Graphics::imageOrientationFromExif(value);
        auto expected = eacp::Graphics::applyOrientation(stored, orientation);
        auto bytes = taggedJpeg(value);
        check(Image::readOrientation(bytes) == orientation);

        auto image = Image::decode(bytes);
        check(image.width() == expected.width());
        check(image.height() == expected.height());

        using namespace ImageCodecOrientation;
        for (auto row = 0; row < 2; ++row)
            for (auto column = 0; column < 2; ++column)
                check(quadrantAt(image, column, row)
                      == quadrantAt(expected, column, row));
    }
};

auto tDecodeKeepsStoredOrientation =
    test("Image/decodeCanKeepTheStoredOrientation") = []
{
    auto options = eacp::Graphics::ImageDecodeOptions {.applyOrientation = false};
    auto image = Image::decode(taggedJpeg(6), options);
    check(image.width() == 32 && image.height() == 64);

    using namespace ImageCodecOrientation;
    check(quartersAre(image, red, green, blue, white));
};

auto tLoadAppliesOrientation = test("Image/loadTurnsAnExifRotate90Upright") = []
{
    const auto temporary = eacp::TemporaryFile {".jpg"};
    auto bytes = taggedJpeg(6);
    eacp::Files::writeFile(temporary.path(), bytes);

    auto image = Image::load(temporary.path());
    check(image.width() == 64 && image.height() == 32);

    auto stored =
        Image::load(temporary.path(),
                    eacp::Graphics::ImageDecodeOptions {.applyOrientation = false});
    check(stored.width() == 32 && stored.height() == 64);
};

auto tUntaggedJpegIsNormal = test("Image/untaggedJpegReadsAsNormal") = []
{
    auto bytes = ImageCodecOrientation::quadrants().toJpeg();
    check(Image::readOrientation(bytes) == eacp::Graphics::ImageOrientation::normal);
    check(Image::readOrientation(ImageCodecOrientation::quadrants().toPng())
          == eacp::Graphics::ImageOrientation::normal);
};
