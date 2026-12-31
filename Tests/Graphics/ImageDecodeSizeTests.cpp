#include "ImagePatterns.h"
#include "TaggedPng.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Graphics/Image/AreaDownscaler.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <vector>

namespace ImageDecodeSizeTests
{
using namespace nano;
using eacp::Graphics::coveringImageSize;
using eacp::Graphics::Image;
using eacp::Graphics::ImageData;
using eacp::Graphics::ImageDecodeOptions;
using eacp::Graphics::ImageSize;

Image decodeCovering(const ImageData& bytes, int width, int height)
{
    return Image::decode(bytes, {.minimumSize = {width, height}});
}

ImageSize sizeOf(const Image& image)
{
    return {image.width(), image.height()};
}

std::uint8_t nextNoise(std::uint32_t& state)
{
    state = state * 1664525u + 1013904223u;
    return static_cast<std::uint8_t>(state >> 24);
}

// Gradients with a hard diagonal edge and mild per-pixel noise.
Image makePhoto(int width, int height, bool translucent = false)
{
    auto image = Image(width, height);
    auto* out = image.prepareForOverwrite(width, height);
    auto noise = std::uint32_t {7};

    for (auto y = 0; y < height; ++y)
        for (auto x = 0; x < width; ++x)
        {
            auto isAboveEdge = x * height > y * width;
            *out++ =
                static_cast<std::uint8_t>(x * 200 / width + nextNoise(noise) % 32);
            *out++ = static_cast<std::uint8_t>(y * 255 / height);
            *out++ = isAboveEdge ? 220 : 40;
            *out++ = !translucent ? 255
                                  : static_cast<std::uint8_t>(255 - x * 200 / width);
        }

    return image;
}

Image whiteDiscOnTransparency(int side)
{
    auto image = Image(side, side);
    auto* out = image.prepareForOverwrite(side, side);
    auto centre = side / 2;
    auto radius = side * 2 / 5;

    for (auto y = 0; y < side; ++y)
        for (auto x = 0; x < side; ++x, out += 4)
        {
            auto dx = x - centre;
            auto dy = y - centre;
            auto isInside = dx * dx + dy * dy < radius * radius;
            std::fill_n(out, 4, static_cast<std::uint8_t>(isInside ? 255 : 0));
        }

    return image;
}

int countTranslucentPixels(const Image& image)
{
    auto count = 0;
    for (auto i = 3; i < image.pixels().size(); i += 4)
        if (image.pixels()[i] > 0 && image.pixels()[i] < 255)
            ++count;

    return count;
}

bool everyVisiblePixelIsWhite(const Image& image)
{
    constexpr auto faintestAlpha = 8;
    const auto& pixels = image.pixels();

    for (auto i = 0; i < pixels.size(); i += 4)
        if (pixels[i + 3] >= faintestAlpha
            && std::min({pixels[i], pixels[i + 1], pixels[i + 2]}) < 250)
            return false;

    return true;
}

double overlap(double firstStart, double firstEnd, double start, double end)
{
    return std::max(0.0, std::min(firstEnd, end) - std::max(firstStart, start));
}

// The straight-alpha pixel a premultiplied area average gives.
std::array<double, 4> areaAverage(const Image& image, ImageSize target, int x, int y)
{
    auto stepX = static_cast<double>(image.width()) / target.width;
    auto stepY = static_cast<double>(image.height()) / target.height;
    auto sums = std::array<double, 4> {};

    auto lastRow = std::min(image.height(), static_cast<int>((y + 1) * stepY) + 1);
    auto lastColumn = std::min(image.width(), static_cast<int>((x + 1) * stepX) + 1);

    for (auto row = static_cast<int>(y * stepY); row < lastRow; ++row)
        for (auto column = static_cast<int>(x * stepX); column < lastColumn;
             ++column)
        {
            auto weight = overlap(column, column + 1, x * stepX, (x + 1) * stepX)
                          * overlap(row, row + 1, y * stepY, (y + 1) * stepY);
            const auto* pixel =
                image.pixels().data() + (row * image.width() + column) * 4;
            auto alpha = weight * pixel[3];
            for (auto channel = 0; channel < 3; ++channel)
                sums[channel] += pixel[channel] * alpha;
            sums[3] += alpha;
        }

    for (auto channel = 0; channel < 3; ++channel)
        sums[channel] = sums[3] > 0.0 ? sums[channel] / sums[3] : 0.0;
    sums[3] /= stepX * stepY;
    return sums;
}

struct Difference
{
    double mean = 0.0;
    double largest = 0.0;
};

Difference differenceFromAverage(const Image& reduced, const Image& full)
{
    auto result = Difference {};
    for (auto y = 0; y < reduced.height(); ++y)
        for (auto x = 0; x < reduced.width(); ++x)
        {
            auto expected = areaAverage(full, sizeOf(reduced), x, y);
            const auto* pixel =
                reduced.pixels().data() + (y * reduced.width() + x) * 4;
            for (auto channel = 0; channel < 4; ++channel)
            {
                auto difference = std::abs(pixel[channel] - expected[channel]);
                result.mean += difference;
                result.largest = std::max(result.largest, difference);
            }
        }

    result.mean /= reduced.width() * reduced.height() * 4;
    return result;
}

bool isCloseToAverage(const ImageData& bytes, int width, int height)
{
    auto reduced = decodeCovering(bytes, width, height);
    auto difference = differenceFromAverage(reduced, Image::decode(bytes));
    auto isClose = difference.mean < 1.0 && difference.largest < 32.0;

    if (!isClose)
        eacp::LOG("mean difference " + std::to_string(difference.mean) + ", largest "
                  + std::to_string(difference.largest));

    return reduced.isValid() && isClose;
}

ImageData toImageData(const TaggedPng::Bytes& bytes)
{
    auto data = ImageData(static_cast<int>(bytes.size()));
    std::copy(bytes.begin(), bytes.end(), data.data());
    return data;
}

auto tCoveringRounding = test("ImageDecodeSize/otherSideIsRoundedUp") = []
{
    check(coveringImageSize({1890, 1843}, {48, 47}) == ImageSize {49, 47});
    check(coveringImageSize({1000, 500}, {100, 50}) == ImageSize {100, 50});
    check(coveringImageSize({1000, 501}, {100, 0}) == ImageSize {100, 51});
    check(coveringImageSize({1000, 500}, {0, 33}) == ImageSize {66, 33});
};

auto tCoveringNeverUpscales = test("ImageDecodeSize/neverLargerThanNatural") = []
{
    auto natural = ImageSize {100, 50};
    check(coveringImageSize(natural, {}) == natural);
    check(coveringImageSize(natural, {-3, -1}) == natural);
    check(coveringImageSize(natural, {100, 1}) == natural);
    check(coveringImageSize(natural, {1, 50}) == natural);
    check(coveringImageSize(natural, {5000, 5000}) == natural);
};

auto tCoveringAlwaysCovers = test("ImageDecodeSize/coversEveryMinimum") = []
{
    auto natural = ImageSize {97, 41};
    for (auto width = 0; width <= natural.width; ++width)
        for (auto height = 0; height <= natural.height; ++height)
        {
            auto size = coveringImageSize(natural, {width, height});
            check(size.isValid());
            check(size.width >= width && size.height >= height);
            check(size.width <= natural.width && size.height <= natural.height);
            check(coveringImageSize({natural.height, natural.width}, {height, width})
                  == ImageSize {size.height, size.width});
        }
};

auto tCoveringHugeSides = test("ImageDecodeSize/hugeSidesDoNotOverflow") = []
{
    constexpr auto huge = 2000000000;
    check(coveringImageSize({huge, huge}, {1000000000, 1})
          == ImageSize {1000000000, 1000000000});
    check(coveringImageSize({huge, 1}, {10, 0}) == ImageSize {10, 1});
};

auto tReadSizeMatchesDecode = test("ImageDecodeSize/readSizeMatchesDecode") = []
{
    auto photo = makePhoto(37, 21);
    check(Image::readSize(photo.toPng()) == sizeOf(photo));
    check(Image::readSize(photo.toJpeg()) == sizeOf(photo));

    for (auto orientation = 1; orientation <= 8; ++orientation)
    {
        auto bytes = ImagePatterns::withExifOrientation(photo.toJpeg(), orientation);

        for (auto applied: {true, false})
            for (auto raw: {true, false})
            {
                auto options =
                    ImageDecodeOptions {.applyOrientation = applied, .rawData = raw};
                auto natural = Image::readSize(bytes, options);
                check(natural == sizeOf(Image::decode(bytes, options)));

                options.minimumSize = {5, 5};
                check(Image::readSize(bytes, options) == natural);
                check(sizeOf(Image::decode(bytes, options))
                      == coveringImageSize(natural, {5, 5}));
            }
    }
};

auto tDecodesToCoveringSize = test("ImageDecodeSize/decodesToTheCoveringSize") = []
{
    auto photo = makePhoto(301, 203);
    for (const auto& bytes: {photo.toPng(), photo.toJpeg()})
        for (auto minimum: {ImageSize {1, 1},
                            ImageSize {7, 0},
                            ImageSize {0, 13},
                            ImageSize {37, 25},
                            ImageSize {75, 51},
                            ImageSize {150, 101},
                            ImageSize {151, 102},
                            ImageSize {200, 20},
                            ImageSize {300, 202}})
        {
            auto image = decodeCovering(bytes, minimum.width, minimum.height);
            check(image.isValid());
            check(sizeOf(image) == coveringImageSize(sizeOf(photo), minimum));
        }
};

auto tNoReductionIsFullDecode =
    test("ImageDecodeSize/minimumAtOrAboveNaturalIsTheFullDecode") = []
{
    auto bytes = makePhoto(40, 30, true).toPng();
    auto full = Image::decode(bytes);
    check(decodeCovering(bytes, 0, 0) == full);
    check(decodeCovering(bytes, 40, 30) == full);
    check(decodeCovering(bytes, 400, 1) == full);
};

auto tExtremeAspect = test("ImageDecodeSize/aThinImageKeepsBothSides") = []
{
    for (const auto& size: {ImageSize {3000, 2}, ImageSize {3000, 1}})
    {
        auto wide = makePhoto(size.width, size.height).toPng();
        auto tall = makePhoto(size.height, size.width).toPng();
        check(sizeOf(decodeCovering(wide, 10, 0)) == ImageSize {10, 1});
        check(sizeOf(decodeCovering(wide, 1, 1)).height == 1);
        check(sizeOf(decodeCovering(tall, 0, 10)) == ImageSize {1, 10});
    }
};

auto tNoDarkFringe = test("ImageDecodeSize/transparencyLeavesNoFringe") = []
{
    for (auto naturalSide: {256, 1100})
    {
        auto bytes = whiteDiscOnTransparency(naturalSide).toPng();
        for (auto side: {15, 100, 200})
        {
            auto reduced = decodeCovering(bytes, side, side);
            check(sizeOf(reduced) == ImageSize {side, side});
            check(reduced.pixels()[3] == 0);
            check(countTranslucentPixels(reduced) > 0);
            check(everyVisiblePixelIsWhite(reduced));
        }
    }
};

auto tOpaqueAlphaChannel =
    test("ImageDecodeSize/anOpaqueImageWithAnAlphaChannelStaysOpaque") = []
{
    auto photo = makePhoto(1200, 900);
    auto almostOpaque = photo;
    almostOpaque.set(0, 0, {0.f, 0.f, 0.f, 0.99f});
    check(isCloseToAverage(almostOpaque.toPng(), 48, 0));
    check(isCloseToAverage(photo.toPng(), 48, 0));
};

auto tOrientedReduction = test("ImageDecodeSize/reducesAnExifRotatedJpeg") = []
{
    auto jpeg = makePhoto(320, 192).toJpeg(0.95f);
    for (auto orientation = 1; orientation <= 8; ++orientation)
    {
        auto bytes = ImagePatterns::withExifOrientation(jpeg, orientation);
        check(isCloseToAverage(bytes, 20, 20));
    }
};

auto tCorruptData = test("ImageDecodeSize/corruptDataFailsCleanly") = []
{
    auto garbage = ImageData(200);
    for (auto i = 0; i < garbage.size(); ++i)
        garbage[i] = static_cast<std::uint8_t>(i * 31);

    auto error = std::string {};
    check(!Image::readSize(garbage).isValid());
    check(!Image::decode(garbage, {.minimumSize = {4, 4}}, &error));
    check(!error.empty());

    check(!Image::readSize(ImageData {}).isValid());
    check(!Image::readSize(nullptr, 0).isValid());
    check(!Image::decode(ImageData {}, {.minimumSize = {4, 4}}));

    auto png = makePhoto(64, 64).toPng();
    auto signatureOnly = ImageData(8);
    std::copy_n(png.data(), 8, signatureOnly.data());
    check(!Image::readSize(signatureOnly).isValid());
    check(!Image::decode(signatureOnly, {.minimumSize = {4, 4}}));
};

auto tTruncatedData = test("ImageDecodeSize/truncatedDataNeverMisreportsSize") = []
{
    auto photo = makePhoto(200, 150);
    for (const auto& bytes: {photo.toPng(), photo.toJpeg()})
        for (auto kept: {bytes.size() / 2, bytes.size() * 9 / 10})
        {
            auto truncated = ImageData(kept);
            std::copy_n(bytes.data(), kept, truncated.data());

            auto error = std::string {};
            auto image = Image::decode(truncated, {.minimumSize = {20, 15}}, &error);
            check(image ? sizeOf(image) == ImageSize {20, 15} : !error.empty());
        }
};

auto tColourMatchesAverage = test("ImageDecodeSize/opaqueColourIsTheAverage") = []
{
    auto photo = makePhoto(640, 480);
    for (const auto& bytes: {photo.toPng(), photo.toJpeg(0.95f)})
    {
        check(isCloseToAverage(bytes, 48, 0));
        check(isCloseToAverage(bytes, 160, 0));
        check(isCloseToAverage(bytes, 233, 0));
        check(isCloseToAverage(bytes, 500, 0));
    }
};

auto tTranslucentMatchesAverage =
    test("ImageDecodeSize/translucentColourIsTheAverage") = []
{
    auto bytes = makePhoto(640, 480, true).toPng();
    check(isCloseToAverage(bytes, 48, 0));
    check(isCloseToAverage(bytes, 233, 0));
    check(isCloseToAverage(bytes, 500, 0));
};

auto tTranslucentIsExact =
    test("ImageDecodeSize/translucentReductionIsTheFullDecodeDownscaled") = []
{
    if (!eacp::Platform::isApple())
        return;

    for (auto side: {3, 64, 65, 1100})
    {
        auto photo = makePhoto(side, side, true);
        auto bytes = photo.toPng();
        auto target = ImageSize {side * 2 / 3, side * 2 / 3};

        check(Image::decode(bytes) == photo);
        check(decodeCovering(bytes, target.width, 0)
              == eacp::Graphics::detail::downscaleByArea(photo, target));
    }
};

auto tTaggedMatchesFull = test("ImageDecodeSize/colourProfileIsHandledAlike") = []
{
    constexpr auto width = 120;
    constexpr auto height = 80;
    auto photo = makePhoto(width, height, true);

    auto rgba = TaggedPng::Bytes {};
    auto rgb = TaggedPng::Bytes {};
    auto grey = TaggedPng::Bytes {};
    for (auto i = 0; i < width * height; ++i)
    {
        const auto* pixel = photo.pixels().data() + i * 4;
        rgba.insert(rgba.end(), pixel, pixel + 4);
        rgb.insert(rgb.end(), pixel, pixel + 3);
        grey.push_back(pixel[1]);
    }

    using TaggedPng::makeColourTaggedPng;
    for (const auto& png: {makeColourTaggedPng(width, height, 8, 6, rgba),
                           makeColourTaggedPng(width, height, 8, 2, rgb),
                           makeColourTaggedPng(width, height, 8, 0, grey)})
        check(isCloseToAverage(toImageData(png), 20, 0));
};

auto tRawAveragesChannels = test("ImageDecodeSize/rawDataAveragesEachChannel") = []
{
    auto image = ImagePatterns::imageFromBytes(
        2, 2, {200, 0, 10, 0, 100, 0, 10, 0, 200, 40, 10, 255, 100, 40, 10, 1});
    auto png = image.toPng();
    auto options = ImageDecodeOptions {.rawData = true, .minimumSize = {1, 1}};
    auto stored = Image::decode(png, {.rawData = true});
    auto reduced = Image::decode(png, options);

    check(sizeOf(reduced) == ImageSize {1, 1});
    for (auto channel = 0; channel < 4; ++channel)
    {
        auto sum = 0;
        for (auto i = 0; i < 4; ++i)
            sum += stored.pixels()[i * 4 + channel];
        check(reduced.pixels()[channel] == (sum + 2) / 4);
    }
};

auto tWorkerThreads = test("ImageDecodeSize/decodesOnWorkerThreads") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto photo = makePhoto(320, 240);
    auto png = photo.toPng();
    auto jpeg = photo.toJpeg();
    auto expectedPng = decodeCovering(png, 40, 30);
    auto expectedJpeg = decodeCovering(jpeg, 40, 30);

    constexpr auto workerCount = 4;
    auto matched = std::array<bool, workerCount> {};
    {
        auto workers = std::vector<eacp::Threads::Thread> {};
        for (auto& result: matched)
            workers.emplace_back(
                [&]
                {
                    result = Image::readSize(png) == sizeOf(photo)
                             && decodeCovering(png, 40, 30) == expectedPng
                             && decodeCovering(jpeg, 40, 30) == expectedJpeg;
                });

        for (auto& worker: workers)
            worker.join();
    }

    check(std::ranges::all_of(matched, [](bool result) { return result; }));
};
} // namespace ImageDecodeSizeTests
