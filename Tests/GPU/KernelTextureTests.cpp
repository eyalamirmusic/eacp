#include "Buffers.h"
#include "Common.h"

#if defined(_WIN32)
#include "DebugLayerErrors-Windows.h"
#endif

#include <eacp/TestSupport/LogCapture.h>

#include <cstdint>
#include <optional>
#include <string>

// Kernels reading the textures a 2D canvas samples: a glyph atlas committed and
// replaced between submissions, and a render target drawn in the same frame.
// Self-skips without a device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace KernelTextureTests
{
namespace
{
using Bytes = Vector<std::uint8_t>;
using Words = Vector<std::uint32_t>;

struct TexelRect
{
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;

    int count() const { return width * height; }
};

struct Pixels
{
    std::uint8_t& at(int x, int y, int channel = 0)
    {
        return bytes[(y * width + x) * channels + channel];
    }

    const std::uint8_t& at(int x, int y, int channel = 0) const
    {
        return bytes[(y * width + x) * channels + channel];
    }

    std::uint32_t word(int x, int y) const
    {
        if (channels == 1)
            return Graphics::packRgba8(at(x, y), 0, 0);

        return (std::uint32_t) at(x, y, 0) | (std::uint32_t) at(x, y, 1) << 8
               | (std::uint32_t) at(x, y, 2) << 16
               | (std::uint32_t) at(x, y, 3) << 24;
    }

    Words words(const TexelRect& rect) const
    {
        auto found = Words {};

        for (auto y = 0; y < rect.height; ++y)
            for (auto x = 0; x < rect.width; ++x)
                found.add(word(rect.left + x, rect.top + y));

        return found;
    }

    int width = 0;
    int height = 0;
    int channels = 1;
    Bytes bytes;
};

Pixels blankPixels(int width, int height, int channels)
{
    auto pixels = Pixels {width, height, channels, {}};
    pixels.bytes.resize(width * height * channels, 0);
    return pixels;
}

// Every value of a byte in any 256 neighbouring texels of a row.
void fillPattern(Pixels& pixels, const TexelRect& rect, int seed)
{
    for (auto y = 0; y < rect.height; ++y)
        for (auto x = 0; x < rect.width; ++x)
            for (auto channel = 0; channel < pixels.channels; ++channel)
                pixels.at(rect.left + x, rect.top + y, channel) =
                    (std::uint8_t) (x + 37 * y + 85 * channel + seed);
}

Pixels patternedPixels(int width, int height, int channels, int seed = 0)
{
    auto pixels = blankPixels(width, height, channels);
    fillPattern(pixels, {0, 0, width, height}, seed);
    return pixels;
}

TextureFormat formatOf(const Pixels& pixels)
{
    return pixels.channels == 1 ? TextureFormat::R8Unorm : TextureFormat::RGBA8Unorm;
}

Texture textureOf(const Pixels& pixels)
{
    auto descriptor = TextureDescriptor {
        .width = pixels.width, .height = pixels.height, .format = formatOf(pixels)};
    return Device::shared().makeTexture(descriptor, pixels.bytes.data());
}

Texture targetOf(const TexelRect& rect, TextureFormat format)
{
    auto descriptor = TextureDescriptor {.width = rect.width,
                                         .height = rect.height,
                                         .format = format,
                                         .renderTarget = true};
    return Device::shared().makeTexture(descriptor);
}

void commitRegion(Texture& texture, const Pixels& pixels, const TexelRect& rect)
{
    texture.update({(float) rect.left,
                    (float) rect.top,
                    (float) rect.width,
                    (float) rect.height},
                   &pixels.at(rect.left, rect.top),
                   pixels.width * pixels.channels);
}

// One word per texel, red in the low byte.
struct TexelWords final : ComputeProgram
{
    TexelWords()
    {
        compile();
        prepare();
    }

    void define() override
    {
        auto p = threadPosition();
        auto texel = fetch(image, int2(toInt(p.x + left), toInt(p.y + top)));
        write(words, p.y * gridWidth() + p.x, packUnorm8x4(texel));
    }

    Uniform<Texture2D> image;
    Uniform<UIntOutputBuffer> words;
    Uniform<UInt> left;
    Uniform<UInt> top;

    EACP_SHADER(image, words, left, top)
};

constexpr auto slowReads = 4096;

// Each thread reads its row of the rect over and over, and writes the sum of the
// red bytes.
struct SlowRowSums final : ComputeProgram
{
    SlowRowSums()
    {
        compile();
        prepare();
    }

    void define() override
    {
        auto p = threadPosition();
        auto total = var(0u);
        auto i = var(0);

        auto addTexel = [&]
        {
            auto x = left + (p.x + toUInt(i)) % gridWidth();
            auto texel = fetch(image, int2(toInt(x), toInt(p.y + top)));
            total += packUnorm8x4(texel) & 255u;
            i += 1;
        };
        loop(i < slowReads, addTexel);

        write(words, p.y * gridWidth() + p.x, total.get());
    }

    Uniform<Texture2D> image;
    Uniform<UIntOutputBuffer> words;
    Uniform<UInt> left;
    Uniform<UInt> top;

    EACP_SHADER(image, words, left, top)
};

Words slowSums(const Pixels& pixels, const TexelRect& rect)
{
    check(slowReads % rect.width == 0);
    auto sums = Words {};

    for (auto y = 0; y < rect.height; ++y)
    {
        auto row = 0u;

        for (auto x = 0; x < rect.width; ++x)
            row += pixels.at(rect.left + x, rect.top + y);

        for (auto x = 0; x < rect.width; ++x)
            sums.add(row * (std::uint32_t) (slowReads / rect.width));
    }

    return sums;
}

template <typename Kernel>
void dispatchOver(ComputePass& pass,
                  Kernel& kernel,
                  const Texture& texture,
                  const TexelRect& rect,
                  const Buffer& words)
{
    kernel.image = texture;
    kernel.words = words;
    kernel.left = (std::uint32_t) rect.left;
    kernel.top = (std::uint32_t) rect.top;
    pass.dispatch(kernel, rect.width, rect.height);
}

template <typename Kernel>
void submitOver(Kernel& kernel,
                const Texture& texture,
                const TexelRect& rect,
                const Buffer& words)
{
    auto commands = Device::shared().makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        dispatchOver(pass, kernel, texture, rect, words);
    }

    commands.submit();
}

Buffer wordsFor(const TexelRect& rect)
{
    return outputBuffer<std::uint32_t>(rect.count());
}

bool holds(const Buffer& buffer, const Words& expected)
{
    return readBack<std::uint32_t>(buffer, expected.size()) == expected;
}

// Draws a rect of a texture over the whole of a target of the rect's size.
struct TexelQuad final : ShaderProgram
{
    TexelQuad(const Texture& texture, const TexelRect& rect, TextureFormat target)
    {
        compile();

        const auto width = (float) texture.width();
        const auto height = (float) texture.height();
        auto vertices = Vector<TexturedQuadVertex> {};

        for (auto vertex: fullTexturedQuad)
        {
            vertex.uv[0] =
                ((float) rect.left + vertex.uv[0] * (float) rect.width) / width;
            vertex.uv[1] =
                ((float) rect.top + vertex.uv[1] * (float) rect.height) / height;
            vertices.add(vertex);
        }

        setVertices(vertices);
        image = texture;
        prepare(1,
                false,
                PrimitiveTopology::Triangles,
                BlendMode::None,
                pixelFormatFor(target));
    }

    void define() override
    {
        auto position = vertexInput(&TexturedQuadVertex::position);
        auto uv = vertexInput(&TexturedQuadVertex::uv);

        setPosition(float4(position, 0.f, 1.f));
        setFragment(sample(image, varying(uv)));
    }

    Uniform<Texture2D> image;

    EACP_SHADER(image)
};

void drawInto(Frame& frame, const Texture& target, TexelQuad& quad)
{
    auto pass = frame.beginPass(target);
    pass.draw(quad);
}

// Fails on what D3D12's debug layer or, with EACP_VK_VALIDATION=1, Vulkan's
// validation layer reports. Metal's (MTL_DEBUG_LAYER=1) aborts by itself.
void runValidated(const Callback& work)
{
#if defined(_WIN32)
    auto queue = debugLayerQueue();
    getD3D12Context(Device::shared()).waitIdle();
    takeFirstError(queue.get());
    work();
    getD3D12Context(Device::shared()).waitIdle();
    const auto error = takeFirstError(queue.get());
    check(error.empty(), "D3D12 debug layer: " + error);
#else
    const auto log = LogCapture {};
    work();
    check(!log.saw("VUID-"), log.read());
#endif
}

void runValidatedFrame(const FrameDraw& draw)
{
    auto frame = [&] { runFrame(draw); };
    runValidated(frame);
}

void checkFetch(const Pixels& pixels, const TexelRect& rect)
{
    auto texture = textureOf(pixels);
    auto words = wordsFor(rect);
    auto kernel = TexelWords {};

    submitOver(kernel, texture, rect, words);
    check(holds(words, pixels.words(rect)));
}

constexpr auto atlasSize = 128;
constexpr auto firstGlyphs = TexelRect {3, 5, 64, 64};
constexpr auto newGlyphs = TexelRect {71, 9, 40, 24};

constexpr auto grownSize = 2 * atlasSize;
constexpr auto grownGlyphs = TexelRect {atlasSize + 7, 100, 64, 64};

constexpr auto layerSide = 64;
constexpr auto wholeLayer = TexelRect {0, 0, layerSide, layerSide};
constexpr auto layerPart = TexelRect {9, 21, 32, 16};

enum class EarlierReader
{
    submittedKernel,
    draw,
    frameKernel
};

// The earlier reader never overlaps the commit: what a reader still running sees
// of the texels an update overwrites is unspecified.
void checkCommitAfter(EarlierReader reader)
{
    auto pixels = blankPixels(atlasSize, atlasSize, 1);
    fillPattern(pixels, firstGlyphs, 11);
    auto atlas = textureOf(pixels);
    fillPattern(pixels, newGlyphs, 90);

    constexpr auto shownFormat = TextureFormat::RGBA8Unorm;
    auto shownFirst = targetOf(firstGlyphs, shownFormat);
    auto shownNew = targetOf(newGlyphs, shownFormat);
    auto firstQuad = TexelQuad {atlas, firstGlyphs, shownFormat};
    auto newQuad = TexelQuad {atlas, newGlyphs, shownFormat};

    auto slowKernel = SlowRowSums {};
    auto kernel = TexelWords {};
    auto slowWords = wordsFor(firstGlyphs);
    auto newWords = wordsFor(newGlyphs);

    auto readFirst = [&](Frame& frame)
    {
        if (reader == EarlierReader::draw)
        {
            drawInto(frame, shownFirst, firstQuad);
        }
        else if (reader == EarlierReader::frameKernel)
        {
            auto pass = frame.beginCompute();
            dispatchOver(pass, slowKernel, atlas, firstGlyphs, slowWords);
        }
        else
        {
            auto pause = Frame::Pause {frame};
            submitOver(slowKernel, atlas, firstGlyphs, slowWords);
        }
    };

    auto draw = [&](Frame& frame)
    {
        readFirst(frame);
        commitRegion(atlas, pixels, newGlyphs);

        {
            auto pause = Frame::Pause {frame};
            submitOver(kernel, atlas, newGlyphs, newWords);
        }

        drawInto(frame, shownNew, newQuad);
    };
    runValidatedFrame(draw);

    if (reader == EarlierReader::draw)
        check(readLevel(shownFirst, 0) == pixels.words(firstGlyphs),
              "the earlier draw");
    else
        check(holds(slowWords, slowSums(pixels, firstGlyphs)), "the earlier kernel");

    check(holds(newWords, pixels.words(newGlyphs)), "the later kernel");
    check(readLevel(shownNew, 0) == pixels.words(newGlyphs), "the later draw");
}
} // namespace

auto tFetchR8 = test("KernelTexture/fetchReadsTheBytesOfAnR8Atlas") = []
{
    if (hasDevice())
        checkFetch(patternedPixels(300, 12, 1), {17, 3, 256, 5});
};

auto tFetchRgba8 = test("KernelTexture/fetchReadsTheBytesOfAnRgba8Atlas") = []
{
    if (hasDevice())
        checkFetch(patternedPixels(300, 12, 4), {17, 3, 256, 5});
};

auto tCommitAfterKernel =
    test("KernelTexture/aCommitBehindASubmittedKernelReachesTheNext") = []
{
    if (hasDevice())
        checkCommitAfter(EarlierReader::submittedKernel);
};

auto tCommitAfterDraw =
    test("KernelTexture/aCommitBehindADrawOfTheFrameReachesTheNextKernel") = []
{
    if (hasDevice())
        checkCommitAfter(EarlierReader::draw);
};

auto tCommitAfterFrameKernel =
    test("KernelTexture/aCommitBehindAKernelOfTheFrameReachesTheNext") = []
{
    if (hasDevice())
        checkCommitAfter(EarlierReader::frameKernel);
};

auto tCommitInPause =
    test("KernelTexture/aCommitWithinAPauseReachesTheNextKernel") = []
{
    if (!hasDevice())
        return;

    auto pixels = blankPixels(atlasSize, atlasSize, 1);
    fillPattern(pixels, firstGlyphs, 11);
    auto atlas = textureOf(pixels);
    fillPattern(pixels, newGlyphs, 90);

    auto slowKernel = SlowRowSums {};
    auto kernel = TexelWords {};
    auto slowWords = wordsFor(firstGlyphs);
    auto newWords = wordsFor(newGlyphs);

    auto draw = [&](Frame& frame)
    {
        auto pause = Frame::Pause {frame};
        submitOver(slowKernel, atlas, firstGlyphs, slowWords);
        commitRegion(atlas, pixels, newGlyphs);
        submitOver(kernel, atlas, newGlyphs, newWords);
    };
    runValidatedFrame(draw);

    check(holds(slowWords, slowSums(pixels, firstGlyphs)), "the earlier kernel");
    check(holds(newWords, pixels.words(newGlyphs)), "the later kernel");
};

auto tCommitAfterRecordedKernel =
    test("KernelTexture/aCommitBehindAnUnsubmittedKernelReachesTheNext") = []
{
    if (!hasDevice())
        return;

    auto pixels = blankPixels(atlasSize, atlasSize, 1);
    fillPattern(pixels, firstGlyphs, 11);
    auto atlas = textureOf(pixels);
    fillPattern(pixels, newGlyphs, 90);

    auto kernel = TexelWords {};
    auto firstWords = wordsFor(firstGlyphs);
    auto newWords = wordsFor(newGlyphs);

    auto commitBeforeSubmit = [&]
    {
        auto commands = Device::shared().makeCommandBuffer();

        {
            auto pass = commands.beginCompute();
            dispatchOver(pass, kernel, atlas, firstGlyphs, firstWords);
        }

        commitRegion(atlas, pixels, newGlyphs);
        commands.submit();
        submitOver(kernel, atlas, newGlyphs, newWords);
    };
    runValidated(commitBeforeSubmit);

    check(holds(firstWords, pixels.words(firstGlyphs)), "the earlier kernel");
    check(holds(newWords, pixels.words(newGlyphs)), "the later kernel");
};

#if defined(_WIN32)
// D3D12 orders an update behind the texture's recorded readers even where they
// read the texels it overwrites.
auto tOldTexelsInKernel =
    test("KernelTexture/anUnsubmittedKernelKeepsTheTexelsAnUpdateReplaces") = []
{
    if (!hasDevice())
        return;

    const auto before = patternedPixels(layerSide, layerSide, 4, 3);
    const auto after = patternedPixels(layerSide, layerSide, 4, 120);
    auto texture = textureOf(before);
    auto unrelated = textureOf(before);

    auto kernel = TexelWords {};
    auto wordsBefore = wordsFor(wholeLayer);
    auto unrelatedWords = wordsFor(wholeLayer);
    auto wordsAfter = wordsFor(wholeLayer);

    auto updateBeforeSubmit = [&]
    {
        auto commands = Device::shared().makeCommandBuffer();

        {
            auto pass = commands.beginCompute();
            dispatchOver(pass, kernel, texture, wholeLayer, wordsBefore);
        }

        submitOver(kernel, unrelated, wholeLayer, unrelatedWords);
        texture.update(after.bytes.data());
        commands.submit();
        submitOver(kernel, texture, wholeLayer, wordsAfter);
    };
    runValidated(updateBeforeSubmit);

    check(holds(wordsBefore, before.words(wholeLayer)), "the earlier kernel");
    check(holds(wordsAfter, after.words(wholeLayer)), "the later kernel");
};

auto tOldTexelsInOpenPass =
    test("KernelTexture/aDrawOfAnOpenPassKeepsTheTexelsAnUpdateReplaces") = []
{
    if (!hasDevice())
        return;

    const auto before = patternedPixels(layerSide, layerSide, 4, 3);
    const auto after = patternedPixels(layerSide, layerSide, 4, 120);

    auto descriptor = TextureDescriptor {.width = layerSide,
                                         .height = layerSide,
                                         .format = TextureFormat::RGBA8Unorm,
                                         .mipmapped = true};
    auto texture = Device::shared().makeTexture(descriptor, before.bytes.data());
    auto expected = Device::shared().makeTexture(descriptor, after.bytes.data());

    auto shownBefore = targetOf(wholeLayer, descriptor.format);
    auto shownAfter = targetOf(wholeLayer, descriptor.format);
    auto quad = TexelQuad {texture, wholeLayer, descriptor.format};

    auto draw = [&](Frame& frame)
    {
        {
            auto pass = frame.beginPass(shownBefore);
            pass.draw(quad);
            texture.update(after.bytes.data());
        }

        drawInto(frame, shownAfter, quad);
    };
    runValidatedFrame(draw);

    check(readLevel(shownBefore, 0) == before.words(wholeLayer), "the open pass");
    check(readLevel(shownAfter, 0) == after.words(wholeLayer), "the later draw");
    check(readLevel(texture, 1) == readLevel(expected, 1), "the second level");
};
#endif

auto tReplaced = test("KernelTexture/anAtlasReplacedBehindItsReaderKeepsBoth") = []
{
    if (!hasDevice())
        return;

    auto pixels = blankPixels(atlasSize, atlasSize, 1);
    fillPattern(pixels, firstGlyphs, 11);
    auto grown = blankPixels(grownSize, grownSize, 1);
    fillPattern(grown, firstGlyphs, 11);
    fillPattern(grown, grownGlyphs, 90);

    constexpr auto shownFormat = TextureFormat::RGBA8Unorm;
    auto atlas = std::optional<Texture> {textureOf(pixels)};
    auto shown = targetOf(firstGlyphs, shownFormat);
    auto quad = TexelQuad {*atlas, firstGlyphs, shownFormat};

    auto slowKernel = SlowRowSums {};
    auto kernel = TexelWords {};
    auto oldSums = wordsFor(firstGlyphs);
    auto grownSums = wordsFor(grownGlyphs);
    auto keptWords = wordsFor(firstGlyphs);

    auto draw = [&](Frame& frame)
    {
        drawInto(frame, shown, quad);

        auto pause = Frame::Pause {frame};
        submitOver(slowKernel, *atlas, firstGlyphs, oldSums);
        atlas.reset();
        atlas.emplace(textureOf(grown));
        submitOver(slowKernel, *atlas, grownGlyphs, grownSums);
        submitOver(kernel, *atlas, firstGlyphs, keptWords);
    };
    runValidatedFrame(draw);

    check(readLevel(shown, 0) == pixels.words(firstGlyphs), "the draw");
    check(holds(oldSums, slowSums(pixels, firstGlyphs)), "the replaced atlas");
    check(holds(grownSums, slowSums(grown, grownGlyphs)), "the grown atlas");
    check(holds(keptWords, grown.words(firstGlyphs)), "the glyphs uploaded again");
};

// Drawn twice, so that the second pass has a kernel still reading the first.
auto tLayer = test("KernelTexture/aKernelReadsALayerTheFrameDrew") = []
{
    if (!hasDevice())
        return;

    constexpr auto layerFormat = TextureFormat::BGRA8Unorm;
    constexpr auto shownFormat = TextureFormat::RGBA8Unorm;

    const auto first = patternedPixels(layerSide, layerSide, 4, 3);
    const auto second = patternedPixels(layerSide, layerSide, 4, 120);
    auto firstSource = textureOf(first);
    auto secondSource = textureOf(second);

    auto layer = targetOf(wholeLayer, layerFormat);
    auto shown = targetOf(wholeLayer, shownFormat);
    auto firstQuad = TexelQuad {firstSource, wholeLayer, layerFormat};
    auto secondQuad = TexelQuad {secondSource, wholeLayer, layerFormat};
    auto layerQuad = TexelQuad {layer, wholeLayer, shownFormat};

    auto slowKernel = SlowRowSums {};
    auto kernel = TexelWords {};
    auto firstWords = wordsFor(layerPart);
    auto firstSums = wordsFor(wholeLayer);
    auto secondWords = wordsFor(layerPart);

    auto draw = [&](Frame& frame)
    {
        drawInto(frame, layer, firstQuad);

        {
            auto pause = Frame::Pause {frame};
            submitOver(kernel, layer, layerPart, firstWords);
            submitOver(slowKernel, layer, wholeLayer, firstSums);
        }

        drawInto(frame, layer, secondQuad);

        {
            auto pause = Frame::Pause {frame};
            submitOver(kernel, layer, layerPart, secondWords);
        }

        drawInto(frame, shown, layerQuad);
    };
    runValidatedFrame(draw);

    check(holds(firstWords, first.words(layerPart)), "the first drawing");
    check(holds(firstSums, slowSums(first, wholeLayer)), "read while drawn again");
    check(holds(secondWords, second.words(layerPart)), "the second drawing");
    check(readLevel(shown, 0) == second.words(wholeLayer), "the layer drawn");
};
} // namespace KernelTextureTests
