#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/TestSupport/GPUReadback.h>
#include <eacp/TestSupport/GPUValidation.h>
#include <eacp/TestSupport/SoftwareAdapters.h>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace CanvasTesting;

// Images sampled from a texture against its texels and against known colours.
namespace CanvasSampledTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;
using CanvasGPU::SampledImage;
using CanvasGPU::TexelAlpha;

constexpr auto width = 160;
constexpr auto height = 120;
constexpr auto pageWidth = 60;
constexpr auto pageHeight = 44;

using Bytes = Vector<std::uint8_t>;

bool canDraw(const std::string& test)
{
    if (!CanvasGPU::ComputeCanvas::hasDevice())
    {
        reportSkipped(test, "no GPU adapter");
        return false;
    }

    CanvasComputeCommon::requireAdapter();
    return true;
}

// Pixels of every alpha.
GPU::Texture makePage(int seed, int across = pageWidth, int down = pageHeight)
{
    auto bytes = Bytes {};
    bytes.reserve(4 * across * down);

    for (auto y = 0; y < down; ++y)
        for (auto x = 0; x < across; ++x)
            for (auto channel: {73, 151, 211, 37})
                bytes.add((std::uint8_t) (x * channel + y * 89 + seed * 53));

    return GPU::Device::shared().makeTexture(
        {.width = across, .height = down, .format = GPU::TextureFormat::RGBA8Unorm},
        bytes.data());
}

GPU::Texture makeSolid(const Array<std::uint8_t, 4>& texel, int side = 8)
{
    auto bytes = Bytes {};

    for (auto i = 0; i < side * side; ++i)
        for (auto channel: texel)
            bytes.add(channel);

    return GPU::Device::shared().makeTexture(
        {.width = side, .height = side, .format = GPU::TextureFormat::RGBA8Unorm},
        bytes.data());
}

SampledImage placed(const Rect& source, const Rect& destination)
{
    return {.source = source, .destination = destination};
}

// Texels as they are, but through the sampler: a tint that changes no byte.
SampledImage throughSampler(const SampledImage& image)
{
    auto sampled = image;
    sampled.tint[3] = std::nextafter(1.f, 0.f);
    return sampled;
}

template <typename CanvasType>
void drawBackdrop(CanvasType& canvas)
{
    canvas.setFillColor(0.9, 0.35, 0.1, 0.85);
    canvas.fillRect({0, 0, 90, 80});
    canvas.setFillColor(0.1, 0.5, 0.9, 0.6);
    canvas.fillRect({40, 20, 110, 90});
}

template <typename Prepare>
void checkUnscaled(const Prepare& prepare, const std::string& what)
{
    auto page = makePage(1);
    auto texels = ComputeColorCanvas {width, height, Backend::device};
    auto direct = ComputeColorCanvas {width, height, Backend::device};
    auto sampled = ComputeColorCanvas {width, height, Backend::device};
    auto image = placed({7, 5, 48, 33}, {21, 30, 48, 33});

    for (auto* canvas: {&texels, &direct, &sampled})
    {
        drawBackdrop(*canvas);
        prepare(*canvas);
    }

    nano::check(texels.drawTexels(page, {{7, 5, 48, 33, 21, 30}}));
    nano::check(direct.drawSampled(page, image));
    nano::check(sampled.drawSampled(page, throughSampler(image)));

    auto expected = bytesOf(texels.getBitmap());
    nano::check(bytesOf(direct.getBitmap()) == expected, "whole texels, " + what);
    nano::check(bytesOf(sampled.getBitmap()) == expected, "sampled, " + what);
}

auto tBlends = nano::test("Canvas/Compute/quick/deviceSampledBlends") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledBlends"))
        return;

    for (auto mode = 0; mode <= (int) BlendMode::plusLighter; ++mode)
    {
        auto prepare = [&](auto& canvas)
        {
            canvas.setBlendMode((BlendMode) mode);
            canvas.setAlpha(mode % 2 == 0 ? 1.0 : 0.6);
        };
        checkUnscaled(prepare, "blend mode " + std::to_string(mode));
    }
};

auto tClips = nano::test("Canvas/Compute/quick/deviceSampledClips") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledClips"))
        return;

    auto clipRect = Path {};
    clipRect.addRect({30.4, 45.3, 25.5, 30.2});
    auto clipEllipse = Path {};
    clipEllipse.addEllipse({12.5, 48.25, 50, 38});

    for (auto mode: {BlendMode::normal, BlendMode::copy, BlendMode::sourceIn})
    {
        auto inMode = " in mode " + std::to_string((int) mode);
        auto toRect = [&](auto& canvas)
        {
            canvas.setBlendMode(mode);
            canvas.clip(clipRect);
        };
        auto toEllipse = [&](auto& canvas)
        {
            canvas.setBlendMode(mode);
            canvas.clip(clipEllipse);
        };
        auto withShadow = [&](auto& canvas)
        {
            toEllipse(canvas);
            canvas.setShadow({5, -7}, 4.0, 0.1, 0.1, 0.2, 0.8);
        };
        checkUnscaled(toRect, "a rect clip" + inMode);
        checkUnscaled(toEllipse, "a path clip" + inMode);
        checkUnscaled(withShadow, "a clip and a shadow" + inMode);
    }
};

struct Texel
{
    int red = 0;
    int green = 0;
    int blue = 0;
    int alpha = 0;
};

Texel texelAt(const Bytes& bytes, int x, int y)
{
    auto at = 4 * (y * width + x);
    return {bytes[at], bytes[at + 1], bytes[at + 2], bytes[at + 3]};
}

int inkedCount(const Bytes& bytes)
{
    auto count = 0;

    for (auto i = 3; i < bytes.size(); i += 4)
        count += bytes[i] != 0 ? 1 : 0;

    return count;
}

Bytes drawOn(const GPU::Texture& texture, const SampledImage& image)
{
    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    nano::check(canvas.drawSampled(texture, image));
    return bytesOf(canvas.getBitmap());
}

auto tCovered = nano::test("Canvas/Compute/quick/deviceSampledPixels") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledPixels"))
        return;

    auto texture = makeSolid({255, 255, 255, 255});
    auto countOf = [&](const Rect& destination)
    { return inkedCount(drawOn(texture, placed({0, 0, 8, 8}, destination))); };

    nano::check(countOf({10.4, 20.4, 5, 6}) == 5 * 6);
    nano::check(countOf({10.5, 20.5, 5, 6}) == 5 * 6, "centres on the edges");
    nano::check(countOf({10.6, 20.4, 4.8, 6}) == 4 * 6);
    nano::check(countOf({10.6, 20, 0.8, 6}) == 0, "between two centres");
    nano::check(countOf({-4, -3, 10, 10}) == 6 * 7);
    nano::check(countOf({-1e30, -1e30, 2e30, 2e30}) == width * height);
    nano::check(countOf({1e30, 5, 10, 10}) == 0);

    auto edge = drawOn(texture, placed({0, 0, 8, 8}, {10.5, 20.5, 5, 6}));
    nano::check(texelAt(edge, 10, 20).alpha == 255);
    nano::check(texelAt(edge, 15, 26).alpha == 0);
};

// Level n a solid red of 200 - 50n.
GPU::Texture makeRedLevels()
{
    constexpr auto side = 64;
    constexpr auto levels = 4;
    auto bytes = Bytes {};

    for (auto level = 0; level < levels; ++level)
    {
        auto extent = side >> level;

        for (auto i = 0; i < extent * extent; ++i)
            for (auto channel: {200 - 50 * level, 0, 0, 255})
                bytes.add((std::uint8_t) channel);
    }

    return GPU::Device::shared().makeTexture(
        {.width = side,
         .height = side,
         .format = GPU::TextureFormat::RGBA8Unorm,
         .mipLevels = levels},
        bytes.data());
}

auto tLevels = nano::test("Canvas/Compute/quick/deviceSampledLevels") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledLevels"))
        return;

    auto texture = makeRedLevels();
    nano::check(texture.isValid());

    auto redOf = [&](double across, double down)
    {
        auto bytes = drawOn(texture, placed({0, 0, 64, 64}, {4, 4, across, down}));
        return texelAt(bytes, 5, 5).red;
    };
    auto isNear = [](int actual, double expected)
    { return std::abs(actual - expected) <= 1.5; };

    nano::check(redOf(100, 100) == 200, "enlarged");
    nano::check(redOf(64, 64) == 200, "unscaled");
    nano::check(isNear(redOf(32, 32), 150), "halved");
    nano::check(isNear(redOf(16, 64), 100), "the axis reduced further");
    nano::check(isNear(redOf(64.0 / 3, 30), 200 - 50 * std::log2(3.0)), "between");
    nano::check(isNear(redOf(2, 2), 50), "past the last level");
};

auto tColours = nano::test("Canvas/Compute/quick/deviceSampledColours") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledColours"))
        return;

    auto texture = makeSolid({200, 100, 50, 255});
    auto image = placed({0, 0, 8, 8}, {10, 10, 20, 20});
    image.tint = Array {0.5f, 1.f, 2.f, 1.f};
    image.mix = Array {0.f, 0.f, 1.f, 0.25f};

    auto texel = texelAt(drawOn(texture, image), 15, 15);
    nano::check(std::abs(texel.red - 75) <= 1);
    nano::check(std::abs(texel.green - 75) <= 1);
    nano::check(std::abs(texel.blue - 139) <= 1);
    nano::check(texel.alpha == 255);

    image.tint = Array {9.f, -4.f, 1.f, 7.f};
    image.mix = Array {0.f, 0.f, 0.f, 0.f};
    texel = texelAt(drawOn(texture, image), 15, 15);
    nano::check(texel.red == 255 && texel.green == 0 && texel.alpha == 255,
                "colours out of range are cut to it");
};

auto tMirrored = nano::test("Canvas/Compute/quick/deviceSampledSources") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledSources"))
        return;

    auto bytes = Bytes {};

    for (auto channel: {255, 0, 0, 255, 0, 0, 255, 255})
        bytes.add((std::uint8_t) channel);

    auto redThenBlue = GPU::Device::shared().makeTexture(
        {.width = 2, .height = 1, .format = GPU::TextureFormat::RGBA8Unorm},
        bytes.data());
    auto isRedAt = [&](const Rect& source, int x)
    {
        auto drawn = drawOn(redThenBlue, placed(source, {0, 0, 40, 10}));
        nano::check(inkedCount(drawn) == 400);
        return texelAt(drawn, x, 5).red > 128;
    };

    nano::check(isRedAt({0, 0, 2, 1}, 2) && !isRedAt({0, 0, 2, 1}, 37));
    nano::check(!isRedAt({2, 0, -2, 1}, 2) && isRedAt({2, 0, -2, 1}, 37),
                "mirrored");
    nano::check(!isRedAt({1.5, 0, 0, 0}, 2), "an empty source is one colour");
    nano::check(isRedAt({-90, -90, 5, 5}, 20), "before the texture, its edge");
    nano::check(!isRedAt({1e30, 0, 1e30, 1}, 20), "after the texture, its edge");
};

auto tBad = nano::test("Canvas/Compute/quick/deviceSampledBadInput") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledBadInput"))
        return;

    auto texture = makePage(3);
    auto good = placed({0, 0, pageWidth, pageHeight}, {10, 10, 50, 50});
    auto isBlank = [&](const SampledImage& image)
    { return inkedCount(drawOn(texture, image)) == 0; };

    nano::check(!isBlank(good));

    for (auto bad: {std::numeric_limits<double>::quiet_NaN(),
                    std::numeric_limits<double>::infinity()})
    {
        for (auto field = 0; field < 4; ++field)
        {
            auto source = good;
            auto destination = good;
            auto tint = good;
            auto mix = good;
            auto spoil = [&](Rect& rect)
            {
                auto fields = Array {&rect.x, &rect.y, &rect.width, &rect.height};
                *fields[field] = bad;
            };
            spoil(source.source);
            spoil(destination.destination);
            tint.tint[field] = (float) bad;
            mix.mix[field] = (float) bad;

            for (const auto& image: {source, destination, tint, mix})
                nano::check(isBlank(image));
        }
    }

    nano::check(isBlank(placed(good.source, {10, 10, 0, 50})));
    nano::check(isBlank(placed(good.source, {10, 10, 50, -50})));

    constexpr auto huge = std::numeric_limits<double>::max();
    drawOn(texture, placed({-huge, huge, huge, -huge}, {-huge, 0, huge, huge}));
    drawOn(texture, placed({huge, 0, huge, huge}, {0.4, 0.4, 0.2, 1e-300}));
};

auto tSubmissions = nano::test("Canvas/Compute/quick/deviceSampledParts") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledParts"))
        return;

    constexpr auto side = 600;
    constexpr auto small =
        CoverageLimits {.threadFuel = 700, .submissionFuel = 100000};
    auto page = makePage(6);
    auto image = placed({3.3, 5.1, 40, 30}, {-20.3, 7.7, 610, 580});

    for (auto mode: {BlendMode::normal, BlendMode::sourceIn})
    {
        auto drawWith = [&](const CoverageLimits& limits)
        {
            auto canvas = ComputeColorCanvas {side, side, Backend::device, limits};
            canvas.setFillColor(0.3, 0.7, 0.2, 0.8);
            canvas.fillRect({0, 0, 400, side});
            canvas.setBlendMode(mode);
            nano::check(canvas.drawSampled(page, image));
            return bytesOf(canvas.getBitmap());
        };
        nano::check(drawWith({}) == drawWith(small));
    }
};

auto tTextures = nano::test("Canvas/Compute/quick/deviceSampledTextures") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledTextures"))
        return;

    auto red = makeSolid({255, 0, 0, 255});
    auto blue = makeSolid({0, 0, 255, 255});
    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    constexpr auto turns = 6;

    for (auto i = 0; i < turns; ++i)
        nano::check(canvas.drawSampled(
            i % 2 == 0 ? red : blue, placed({0, 0, 8, 8}, {20.0 * i, 10, 25, 20})));

    auto bytes = bytesOf(canvas.getBitmap());

    for (auto i = 0; i < turns; ++i)
    {
        auto texel = texelAt(bytes, 20 * i + 2, 15);
        nano::check((texel.red == 255) == (i % 2 == 0), "each over the last");
    }

    nano::check(canvas.statistics().submissions == 1, "one batch holds them all");
    nano::check(canvas.statistics().images == turns);
};

auto tRefused = nano::test("Canvas/Compute/quick/deviceSampledRefusals") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledRefusals"))
        return;

    auto image = placed({0, 0, 9, 9}, {0, 0, 30, 30});
    auto page = makePage(1);
    auto masks = GPU::Device::shared().makeTexture(
        {.width = 16, .height = 16, .format = GPU::TextureFormat::R8Unorm});

    auto executor = ComputeColorCanvas {width, height, Backend::executor};
    nano::check(!executor.drawSampled(page, image));
    nano::check(inkedCount(bytesOf(executor.getBitmap())) == 0);

    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    nano::check(!canvas.drawSampled(masks, image));
    nano::check(inkedCount(bytesOf(canvas.getBitmap())) == 0);
};

void checkValidFrame(const Testing::FrameDraw& draw)
{
    auto frame = [&] { Testing::runBareFrame(draw); };
    const auto error = Testing::validationErrorIn(frame);
    nano::check(error.empty(), error);
}

auto tInFrame = nano::test("Canvas/Compute/quick/deviceSampledInFrame") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledInFrame"))
        return;

    auto page = makePage(2);
    auto image = placed({2.5, 1.5, 50, 40}, {5.3, 6.8, 130, 100});
    auto expected = drawOn(page, image);
    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    auto shown = GPU::Device::shared().makeTexture(
        {.width = width, .height = height, .renderTarget = true});

    auto show = [&](GPU::Frame& frame)
    {
        {
            auto pause = GPU::Frame::Pause {frame};
            nano::check(canvas.drawSampled(page, image));
        }

        auto redirect = GPU::Frame::Redirect {frame, shown, 1.f};
        canvas.drawInto(frame);
    };
    checkValidFrame(show);

    auto bytes = Bytes {};
    bytes.resize(4 * width * height);
    shown.read(bytes.data());
    nano::check(bytes == expected);
    nano::check(canvas.statistics().blockingWaits == 0);
};

// Texels from the top left, red first.
struct Texels
{
    Texels(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
    {
        bytes.resize(4 * width * height, 0);
    }

    std::uint8_t& at(int x, int y, int channel)
    {
        return bytes[4 * (y * width + x) + channel];
    }

    int clampedAt(int x, int y, int channel) const
    {
        auto column = std::clamp(x, 0, width - 1);
        auto row = std::clamp(y, 0, height - 1);
        return bytes[4 * (row * width + column) + channel];
    }

    int width;
    int height;
    Bytes bytes;
};

GPU::Texture textureOf(const Texels& texels, GPU::TextureFormat format)
{
    auto stored = texels;

    if (format == GPU::TextureFormat::BGRA8Unorm)
        for (auto i = 0; i < stored.bytes.size(); i += 4)
            std::swap(stored.bytes[i], stored.bytes[i + 2]);

    return GPU::Device::shared().makeTexture(
        {.width = texels.width, .height = texels.height, .format = format},
        stored.bytes.data());
}

// Straight colours of every alpha from the top left, clear texels around them.
Texels makeStraightLayer()
{
    constexpr auto contentWidth = 60;
    constexpr auto contentHeight = 44;
    auto texels = Texels {80, 64};

    for (auto y = 0; y < contentHeight; ++y)
        for (auto x = 0; x < contentWidth; ++x)
            for (auto channel = 0; channel < 4; ++channel)
                texels.at(x, y, channel) =
                    (std::uint8_t) (x * (17 + 34 * channel) + y * 89 + 53);

    return texels;
}

Texels premultipliedTexels(const Texels& straight)
{
    auto texels = straight;

    for (auto i = 0; i < texels.bytes.size(); ++i)
        texels.bytes[i] =
            (std::uint8_t) (i % 4 == 3
                                ? straight.bytes[i]
                                : (straight.bytes[i] * straight.bytes[i / 4 * 4 + 3]
                                   + 127)
                                      / 255);

    return texels;
}

Texels solidTexels(const Texels& texels)
{
    auto solid = texels;

    for (auto i = 3; i < solid.bytes.size(); i += 4)
        solid.bytes[i] = 255;

    return solid;
}

constexpr auto colourFormats =
    Array {GPU::TextureFormat::RGBA8Unorm, GPU::TextureFormat::BGRA8Unorm};

// The same colours as straight and as other texels, unscaled.
template <typename Prepare>
void checkAlphaKinds(const Prepare& prepare, const std::string& what)
{
    auto straight = makeStraightLayer();
    auto premultiplied = premultipliedTexels(straight);
    auto image = placed({3, 2, 70, 55}, {21, 30, 70, 55});

    auto drawnFrom =
        [&](const Texels& texels, GPU::TextureFormat format, TexelAlpha alpha)
    {
        auto texture = textureOf(texels, format);
        auto canvas = ComputeColorCanvas {width, height, Backend::device};
        auto drawn = image;
        drawn.texelAlpha = alpha;
        drawBackdrop(canvas);
        prepare(canvas);
        nano::check(canvas.drawSampled(texture, drawn));
        return bytesOf(canvas.getBitmap());
    };

    constexpr auto rgba = GPU::TextureFormat::RGBA8Unorm;
    auto expected = drawnFrom(straight, rgba, TexelAlpha::straight);
    auto expectedSolid =
        drawnFrom(solidTexels(premultiplied), rgba, TexelAlpha::straight);

    for (auto format: colourFormats)
    {
        nano::check(drawnFrom(straight, format, TexelAlpha::straight) == expected,
                    "straight, " + what);
        nano::check(drawnFrom(premultiplied, format, TexelAlpha::premultiplied)
                        == expected,
                    "premultiplied, " + what);
        nano::check(drawnFrom(premultiplied, format, TexelAlpha::opaque)
                        == expectedSolid,
                    "opaque, " + what);
    }
}

auto tAlphaKinds = nano::test("Canvas/Compute/quick/deviceSampledAlphaKinds") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledAlphaKinds"))
        return;

    auto ellipse = Path {};
    ellipse.addEllipse({22.5, 28.25, 60, 48});

    for (auto mode = 0; mode <= (int) BlendMode::plusLighter; ++mode)
    {
        auto prepare = [&](auto& canvas)
        {
            canvas.setBlendMode((BlendMode) mode);
            canvas.setAlpha(mode % 2 == 0 ? 1.0 : 0.6);
        };
        checkAlphaKinds(prepare, "blend mode " + std::to_string(mode));
    }

    auto withClipAndShadow = [&](auto& canvas)
    {
        canvas.clip(ellipse);
        canvas.setShadow({5, -7}, 4.0, 0.1, 0.1, 0.2, 0.8);
    };
    checkAlphaKinds(withClipAndShadow, "a clip and a shadow");
};

using Colour = Array<double, 4>;

// Premultiplied, of 255: a linear sampler clamped to the texture's edges, at texel
// coordinates whose centres are at halves.
Colour linearSample(const Texels& texels, double x, double y)
{
    auto left = std::floor(x - 0.5);
    auto top = std::floor(y - 0.5);
    auto across = x - 0.5 - left;
    auto down = y - 0.5 - top;
    auto colour = Colour {};

    for (auto channel = 0; channel < 4; ++channel)
    {
        auto at = [&](int column, int row)
        {
            return (double) texels.clampedAt(
                (int) left + column, (int) top + row, channel);
        };
        auto upper = std::lerp(at(0, 0), at(1, 0), across);
        auto lower = std::lerp(at(0, 1), at(1, 1), across);
        colour[channel] = std::lerp(upper, lower, down);
    }

    return colour;
}

// How far the canvas is from the compositor's blend of the texels over the backdrop,
// in 255ths.
double largestBlendError(const Texels& texels,
                         GPU::TextureFormat format,
                         const SampledImage& image)
{
    auto texture = textureOf(texels, format);
    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    drawBackdrop(canvas);
    auto backdrop = bytesOf(canvas.getBitmap());
    nano::check(canvas.drawSampled(texture, image));
    auto drawn = bytesOf(canvas.getBitmap());

    const auto& source = image.source;
    const auto& destination = image.destination;
    auto isOpaque = image.texelAlpha == TexelAlpha::opaque;
    auto opacity = (double) image.tint[3];
    auto largest = 0.0;

    for (auto y = 0; y < height; ++y)
    {
        for (auto x = 0; x < width; ++x)
        {
            auto across = (x + 0.5 - destination.x) / destination.width;
            auto down = (y + 0.5 - destination.y) / destination.height;
            auto isInside =
                across >= 0.0 && across < 1.0 && down >= 0.0 && down < 1.0;
            auto over = Colour {};

            if (isInside)
                over = linearSample(texels,
                                    source.x + across * source.width,
                                    source.y + down * source.height);

            if (isInside && isOpaque)
                over[3] = 255.0;

            for (auto channel = 0; channel < 4; ++channel)
            {
                auto at = 4 * (y * width + x) + channel;
                auto expected = over[channel] * opacity
                                + backdrop[at] * (1.0 - over[3] * opacity / 255.0);
                largest = std::max(largest, std::abs(drawn[at] - expected));
            }
        }
    }

    return largest;
}

auto tLayerBlend = nano::test("Canvas/Compute/quick/deviceSampledLayerBlend") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledLayerBlend"))
        return;

    constexpr auto unscaledLimit = 1.31;
    auto scaledLimit = Testing::isOnLlvmpipe() ? 2.96 : 1.42;
    auto layer = premultipliedTexels(makeStraightLayer());
    auto unscaled = placed({0, 0, 60, 44}, {21, 30, 60, 44});
    auto enlarged = placed({0, 0, 60, 44}, {12.3, 9.6, 131, 97});
    auto shifted = placed({0, 0, 60, 44}, {21.4, 30.7, 60, 44});
    auto reduced = placed({0, 0, 60, 44}, {30.2, 25.1, 41, 31});

    for (auto format: colourFormats)
    {
        for (auto alpha: {TexelAlpha::premultiplied, TexelAlpha::opaque})
        {
            for (auto opacity: {1.f, 0.6f, 0.15f})
            {
                auto errorOf = [&](const SampledImage& image)
                {
                    auto layerImage = image;
                    layerImage.texelAlpha = alpha;
                    layerImage.tint[3] = opacity;
                    return largestBlendError(layer, format, layerImage);
                };
                auto scaledError = std::max(
                    {errorOf(enlarged), errorOf(shifted), errorOf(reduced)});
                auto unscaledError = errorOf(unscaled);

                nano::check(unscaledError <= unscaledLimit,
                            "unscaled, off by " + std::to_string(unscaledError));
                nano::check(scaledError <= scaledLimit,
                            "scaled, off by " + std::to_string(scaledError));
            }
        }
    }
};

auto tPremultipliedColours =
    nano::test("Canvas/Compute/quick/deviceSampledPremultipliedColours") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledPremultipliedColours"))
        return;

    auto colourOf = [](const Array<std::uint8_t, 4>& texel,
                       const Array<float, 4>& tint,
                       const Array<float, 4>& mix,
                       TexelAlpha alpha)
    {
        auto image = placed({0, 0, 8, 8}, {10, 10, 20, 20});
        image.tint = tint;
        image.mix = mix;
        image.texelAlpha = alpha;
        return texelAt(drawOn(makeSolid(texel), image), 15, 15);
    };
    auto isNear = [](const Texel& texel, const Colour& expected)
    {
        return std::abs(texel.red - expected[0]) <= 0.51
               && std::abs(texel.green - expected[1]) <= 0.51
               && std::abs(texel.blue - expected[2]) <= 0.51
               && std::abs(texel.alpha - expected[3]) <= 0.51;
    };

    constexpr auto texel = Array<std::uint8_t, 4> {100, 50, 25, 128};
    constexpr auto tint = Array {0.5f, 1.f, 2.f, 0.5f};
    constexpr auto blueMix = Array {0.f, 0.f, 1.f, 0.25f};
    constexpr auto noMix = Array {0.f, 0.f, 0.f, 0.f};

    nano::check(isNear(colourOf(texel, tint, blueMix, TexelAlpha::premultiplied),
                       {18.75, 18.75, 34.75, 64.0}),
                "tinted and mixed");
    nano::check(isNear(colourOf(texel, tint, blueMix, TexelAlpha::opaque),
                       {18.75, 18.75, 50.625, 127.5}),
                "opaque, tinted and mixed");
    nano::check(
        isNear(
            colourOf(texel, {9.f, -4.f, 1.f, 7.f}, noMix, TexelAlpha::premultiplied),
            {128.0, 0.0, 25.0, 128.0}),
        "colours are cut to the alpha, a tint's alpha to 1");
    nano::check(isNear(colourOf({200, 90, 0, 90},
                                {1.f, 1.f, 1.f, 1.f},
                                noMix,
                                TexelAlpha::premultiplied),
                       {90.0, 90.0, 0.0, 90.0}),
                "texels above their alpha are cut to it");
};

// A layer rendered, read, rendered again and read again within one frame.
auto tRenderedInFrame =
    nano::test("Canvas/Compute/quick/deviceSampledRenderedInFrame") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceSampledRenderedInFrame"))
        return;

    constexpr auto layerSide = 128;
    constexpr auto turns = 2;
    auto& device = GPU::Device::shared();
    auto image = placed({0, 0, 60, 44}, {5.3, 6.8, 130, 100});
    image.texelAlpha = TexelAlpha::premultiplied;
    image.tint[3] = 0.7f;

    auto layer = device.makeTexture({.width = layerSide,
                                     .height = layerSide,
                                     .format = GPU::TextureFormat::BGRA8Unorm,
                                     .renderTarget = true});
    auto contents = OwnedVector<ComputeColorCanvas> {};
    auto readers = OwnedVector<ComputeColorCanvas> {};
    auto shown = Vector<GPU::Texture> {};

    for (auto turn = 0; turn < turns; ++turn)
    {
        auto page = makePage(4 + turn);
        auto& content = contents.createNew(60, 44, Backend::device);
        nano::check(content.drawTexels(page, {{0, 0, 60, 44, 0, 0}}));
        content.flush();
        readers.createNew(width, height, Backend::device);
        shown.add(device.makeTexture(
            {.width = width, .height = height, .renderTarget = true}));
    }

    auto show = [&](GPU::Frame& frame)
    {
        for (auto turn = 0; turn < turns; ++turn)
        {
            {
                auto toLayer = GPU::Frame::Redirect {frame, layer, 1.f};
                contents[turn]->drawInto(frame);
            }

            {
                auto pause = GPU::Frame::Pause {frame};
                nano::check(readers[turn]->drawSampled(layer, image));
            }

            auto toShown = GPU::Frame::Redirect {frame, shown[turn], 1.f};
            readers[turn]->drawInto(frame);
        }
    };

    checkValidFrame(show);

    for (auto turn = 0; turn < turns; ++turn)
    {
        auto rendered = Texels {layerSide, layerSide};
        auto bitmap = bytesOf(contents[turn]->getBitmap());

        for (auto i = 0; i < bitmap.size(); ++i)
            rendered.at(i / 4 % 60, i / 4 / 60, i % 4) = bitmap[i];

        auto bytes = Bytes {};
        bytes.resize(4 * width * height);
        shown[turn].read(bytes.data());

        auto uploaded = textureOf(rendered, GPU::TextureFormat::RGBA8Unorm);
        nano::check(bytes == drawOn(uploaded, image),
                    "turn " + std::to_string(turn));
        nano::check(readers[turn]->statistics().blockingWaits == 0);
    }
};
} // namespace CanvasSampledTests
