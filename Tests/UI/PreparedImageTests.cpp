#include "Common.h"

#include <eacp/GPU/Texture/MipChain.h>

#include <NanoTest/NanoTest.h>

#include <optional>

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace PreparedImageTests
{
namespace
{
struct Size
{
    int width = 0;
    int height = 0;
};

constexpr Size sizes[] = {{1, 1}, {8, 8}, {7, 5}, {1, 9}, {33, 1}, {130, 67}};

// Every channel varies, alpha included.
eacp::Graphics::Image translucentNoise(Size size)
{
    auto image = eacp::Graphics::Image {size.width, size.height};
    auto* bytes = image.prepareForOverwrite(size.width, size.height);
    auto state = std::uint32_t {1};

    for (auto i = 0; i < size.width * size.height * 4; ++i)
    {
        state = state * 1664525u + 1013904223u;
        bytes[i] = (std::uint8_t) (state >> 24);
    }

    return image;
}

Vector<std::uint8_t> readLevel(const ImageRef& image, int level)
{
    auto bytes = Vector<std::uint8_t> {};
    bytes.resize(GPU::levelBytes(GPU::TextureFormat::RGBA8Unorm,
                                 GPU::mipExtent(image->width, level),
                                 GPU::mipExtent(image->height, level)));

    image->texture.readSubresource(GPU::TextureRegion::wholeLevel(level),
                                   bytes.data());
    return bytes;
}

MipLevels levelsBelow(const eacp::Graphics::Image& image)
{
    return GPU::buildPictureMipLevels(
        image.pixels().data(), image.width(), image.height());
}

bool holdsChainOf(const ImageRef& uploaded, const eacp::Graphics::Image& source)
{
    auto below = levelsBelow(source);

    if (uploaded == nullptr || uploaded->texture.mipLevels() != below.size() + 1)
        return false;

    if (readLevel(uploaded, 0) != source.pixels())
        return false;

    for (auto level = 1; level <= below.size(); ++level)
        if (readLevel(uploaded, level) != below[level - 1])
            return false;

    return true;
}
} // namespace

auto tHoldsItsLevels = test("PreparedImage/holdsTheLevelsBelowTheImage") = []
{
    for (auto size: sizes)
    {
        auto image = translucentNoise(size);
        auto prepared = PreparedImage {image};

        check(prepared.isValid());
        check(prepared.getImage() == image);
        check(prepared.getLevelsBelow() == levelsBelow(image));
    }
};

auto tHashIsOfSizeAndPixels = test("PreparedImage/hashesTheSizeAndThePixels") = []
{
    auto image = translucentNoise({8, 4});
    auto hash = PreparedImage {image}.getHash();

    check(hash == PreparedImage {translucentNoise({8, 4})}.getHash());
    check(hash != PreparedImage {translucentNoise({4, 8})}.getHash());

    image.set(7, 3, green);

    check(hash != PreparedImage {image}.getHash());
};

auto tEmptyIsInvalid = test("PreparedImage/anEmptyImageIsInvalid") = []
{
    auto prepared = PreparedImage {eacp::Graphics::Image {}};

    check(!prepared.isValid());
    check(prepared.getLevelsBelow().empty());
    check(ImageCache {}.get(prepared) == nullptr);
    check(ImageCache {}.get(PreparedImage {}) == nullptr);
};

auto tEitherWayIsOneTexture = test("ImageCache/preparedOrNotIsOneTexture") = []
{
    if (!hasDevice())
        return;

    for (auto preparedFirst: {true, false})
    {
        auto cache = ImageCache {};
        auto prepared = PreparedImage {translucentNoise({7, 5})};
        auto plain = translucentNoise({7, 5});

        auto first = preparedFirst ? cache.get(prepared) : cache.get(plain);
        auto second = preparedFirst ? cache.get(plain) : cache.get(prepared);

        check(first != nullptr);
        check(first == second);
        check(cache.size() == 1);
    }
};

auto tUploadsTheWholeChain = test("ImageCache/uploadsEveryLevelEitherWay") = []
{
    if (!hasDevice())
        return;

    for (auto size: sizes)
    {
        auto image = translucentNoise(size);

        check(holdsChainOf(ImageCache {}.get(image), image), "plain");
        check(holdsChainOf(ImageCache {}.get(PreparedImage {image}), image),
              "prepared");
    }
};

auto tPreparedOnAnotherThread = test("ImageCache/takesAnImageFromAnotherThread") = []
{
    if (!hasDevice() || !Platform::hasThreads())
        return;

    auto image = translucentNoise({130, 67});
    auto prepared = PreparedImage {};
    auto worker = Threads::Thread {[&] { prepared = PreparedImage {image}; }};
    worker.join();

    auto cache = ImageCache {};
    auto uploaded = cache.get(prepared);

    check(holdsChainOf(uploaded, image));
    check(cache.get(image) == uploaded);
};

auto tLaterWritesAreNotSeen = test("PreparedImage/keepsThePixelsItWasMadeFrom") = []
{
    if (!hasDevice())
        return;

    auto image = translucentNoise({8, 8});
    auto original = translucentNoise({8, 8});
    auto prepared = PreparedImage {image};

    image.set(0, 0, green);

    auto cache = ImageCache {};
    auto uploaded = cache.get(prepared);

    check(holdsChainOf(uploaded, original));
    check(cache.get(image) != uploaded);
};

auto tUploadHoldsNoPixels = test("ImageCache/keepsNoPixelsOfAPreparedImage") = []
{
    if (!hasDevice())
        return;

    auto cache = ImageCache {};
    auto prepared = std::optional {PreparedImage {translucentNoise({8, 8})}};
    auto pixels = prepared->getImage().pixelBuffer();
    auto uploaded = cache.get(*prepared);

    prepared.reset();

    check(uploaded != nullptr);
    check(pixels.expired());
};

auto tWiderThanAnyTexture =
    test("PreparedImage/preparesAnImageWiderThanAnyTexture") = []
{
    constexpr auto width = 99999;

    auto prepared = PreparedImage {translucentNoise({width, 3})};

    check(prepared.isValid());
    check(prepared.getLevelsBelow().size() == GPU::mipLevelCount(width, 3) - 1);
    check(prepared.getLevelsBelow()[0].size() == width / 2 * 4);
};
} // namespace PreparedImageTests
