#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/TestSupport/GPUReadback.h>

#include <limits>

using namespace CanvasTesting;

// Texels drawn from a texture against ColorCanvas drawing the same pixels as images.
namespace CanvasTexelTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;
using CanvasGPU::MaskPlacement;

constexpr auto width = 160;
constexpr auto height = 120;
constexpr auto pageSide = 128;
constexpr auto farthest = std::numeric_limits<int>::max();
constexpr auto nearest = std::numeric_limits<int>::min();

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

struct Page
{
    int side = pageSide;
    Vector<std::uint8_t> bytes;
};

// Pixels of every alpha, a third of them clear and a third opaque.
Page makePage(int seed, int side = pageSide)
{
    auto page = Page {side, {}};
    page.bytes.reserve(4 * side * side);

    for (auto y = 0; y < side; ++y)
    {
        for (auto x = 0; x < side; ++x)
        {
            auto value = (unsigned) (x * 73 + y * 151 + seed * 389 + x * y * 7);
            auto kind = (x / 3 + y / 4 + seed) % 3;
            auto translucent = (std::uint8_t) (value >> 2);
            auto solid = (std::uint8_t) (kind == 1 ? 255 : 0);

            page.bytes.add((std::uint8_t) value);
            page.bytes.add((std::uint8_t) (value * 5));
            page.bytes.add((std::uint8_t) (value * 11 + 40));
            page.bytes.add(kind == 2 ? translucent : solid);
        }
    }

    return page;
}

GPU::Texture textureOf(const Page& page)
{
    auto descriptor =
        GPU::TextureDescriptor {.width = page.side,
                                .height = page.side,
                                .format = GPU::TextureFormat::RGBA8Unorm};
    return GPU::Device::shared().makeTexture(descriptor, page.bytes.data());
}

// Sprites of a glyph's size, many over the ones before and some past the edges.
Vector<MaskPlacement> scatter(int count, int seed)
{
    auto sprites = Vector<MaskPlacement> {};

    for (auto i = 0; i < count; ++i)
        sprites.add({(i * 13 + seed) % 100,
                     (i * 29 + seed) % 100,
                     6 + i * 5 % 19,
                     5 + i * 7 % 21,
                     (i * 23 + seed * 31) % 170 - 12,
                     (i * 11 + seed * 17) % 130 - 10});

    return sprites;
}

// The part of the sprite within its page and the canvas, if any.
std::optional<MaskPlacement> visiblePart(const MaskPlacement& sprite,
                                         int side,
                                         int canvasWidth,
                                         int canvasHeight)
{
    auto cut = [side](std::int64_t source,
                      std::int64_t size,
                      std::int64_t place,
                      std::int64_t canvasSize)
    {
        auto first = std::max({std::int64_t {0}, -source, -place});
        auto last = std::min({size, side - source, canvasSize - place});
        return std::pair {first, last};
    };
    auto [left, right] =
        cut(sprite.sourceLeft, sprite.width, sprite.left, canvasWidth);
    auto [top, bottom] =
        cut(sprite.sourceTop, sprite.height, sprite.top, canvasHeight);

    if (left >= right || top >= bottom)
        return std::nullopt;

    return MaskPlacement {(int) (sprite.sourceLeft + left),
                          (int) (sprite.sourceTop + top),
                          (int) (right - left),
                          (int) (bottom - top),
                          (int) (sprite.left + left),
                          (int) (sprite.top + top)};
}

// Each sprite within its page.
void drawSprites(ColorCanvas& canvas,
                 const Page& page,
                 const Vector<MaskPlacement>& sprites,
                 int canvasHeight = height)
{
    for (const auto& sprite: sprites)
    {
        auto corner = 4 * (sprite.sourceTop * page.side + sprite.sourceLeft);
        auto image = ImageView {
            page.bytes.data() + corner, sprite.width, sprite.height, 4 * page.side};
        auto bottom = canvasHeight - sprite.top - sprite.height;
        auto isDrawn = canvas.drawImage(image,
                                        {(double) sprite.left,
                                         (double) bottom,
                                         (double) sprite.width,
                                         (double) sprite.height});
        nano::check(isDrawn, "the reference draws every sprite");
    }
}

template <typename CanvasType>
void drawBackdrop(CanvasType& canvas)
{
    canvas.setFillColor(0.9, 0.35, 0.1, 0.85);
    canvas.fillRect({0, 0, 90, 80});
    auto ellipse = Path {};
    ellipse.addEllipse({40.5, 20.25, 110, 90});
    canvas.setFillColor(0.1, 0.5, 0.9, 0.6);
    canvas.fill(ellipse);
}

void checkSame(const ComputeColorCanvas& canvas,
               const ColorCanvas& reference,
               const std::string& what)
{
    nano::check(bytesOf(canvas.getBitmap()) == bytesOf(reference.getBitmap()), what);
}

template <typename Prepare, typename Finish>
void checkSprites(const Prepare& prepare,
                  const Finish& finish,
                  const std::string& what,
                  const CoverageLimits& limits = {},
                  int count = 50)
{
    auto page = makePage(1);
    auto texture = textureOf(page);
    auto sprites = scatter(count, 1);
    auto reference = ColorCanvas {width, height};
    auto canvas = ComputeColorCanvas {width, height, Backend::device, limits};

    drawBackdrop(reference);
    prepare(reference);
    drawSprites(reference, page, sprites);
    finish(reference);

    drawBackdrop(canvas);
    prepare(canvas);
    nano::check(canvas.drawTexels(texture, sprites));
    finish(canvas);
    checkSame(canvas, reference, what);
}

auto doNothing = [](auto&) {};

auto tBlends = nano::test("Canvas/Compute/quick/deviceTexelBlends") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceTexelBlends"))
        return;

    for (auto mode = 0; mode <= (int) BlendMode::plusLighter; ++mode)
    {
        for (auto alpha: {1.0, 0.6})
        {
            auto prepare = [&](auto& canvas)
            {
                canvas.setBlendMode((BlendMode) mode);
                canvas.setAlpha(alpha);
            };
            checkSprites(prepare,
                         doNothing,
                         "blend mode " + std::to_string(mode) + " at "
                             + std::to_string(alpha));
        }
    }
};

auto tClips = nano::test("Canvas/Compute/quick/deviceTexelClips") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceTexelClips"))
        return;

    auto clipRect = Path {};
    clipRect.addRect({20.4, 15.3, 100.5, 70.2});
    auto clipEllipse = Path {};
    clipEllipse.addEllipse({12.5, 8.25, 120, 90});

    for (auto mode:
         {BlendMode::normal, BlendMode::multiply, BlendMode::destinationAtop})
    {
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
        auto toBothInLayer = [&](auto& canvas)
        {
            canvas.clip(clipRect);
            canvas.setAlpha(0.7);
            canvas.beginLayer({30, 10, 80, 95});
            toEllipse(canvas);
        };
        auto endLayer = [](auto& canvas) { canvas.endLayer(); };
        auto inMode = " in mode " + std::to_string((int) mode);

        checkSprites(toRect, doNothing, "a rect clip" + inMode);
        checkSprites(toEllipse, doNothing, "a path clip" + inMode);
        checkSprites(toBothInLayer, endLayer, "both clips and a layer" + inMode);
    }
};

auto tParts = nano::test("Canvas/Compute/quick/deviceTexelParts") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceTexelParts"))
        return;

    constexpr auto small =
        CoverageLimits {.threadFuel = 700, .submissionFuel = 20000};
    checkSprites(doNothing, doNothing, "more than one plan holds", {}, 400);
    checkSprites(doNothing, doNothing, "small submissions", small, 400);
};

auto tPages = nano::test("Canvas/Compute/quick/deviceTexelPages") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceTexelPages"))
        return;

    auto pages = Vector<Page> {makePage(3), makePage(4)};
    auto first = textureOf(pages[0]);
    auto second = textureOf(pages[1]);
    auto coverage = Vector<std::uint8_t> {};
    coverage.resize(pageSide * pageSide, 255);
    auto masks =
        GPU::Device::shared().makeTexture({.width = pageSide,
                                           .height = pageSide,
                                           .format = GPU::TextureFormat::R8Unorm},
                                          coverage.data());

    auto reference = ColorCanvas {width, height};
    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    constexpr auto turns = 6;

    for (auto i = 0; i < turns; ++i)
    {
        auto sprites = scatter(20, 5 + i);
        const auto& texture = i % 2 == 0 ? first : second;
        drawSprites(reference, pages[i % 2], sprites);
        nano::check(canvas.drawTexels(texture, sprites));

        reference.setFillColor(0.15 * i, 0.5, 0.9 - 0.15 * i, 0.5);
        canvas.setFillColor(0.15 * i, 0.5, 0.9 - 0.15 * i, 0.5);
        reference.fillRect({10.0 * i, 40, 30, 20});
        nano::check(canvas.fillMasks(masks, {{0, 0, 30, 20, 10 * i, 60}}));
    }

    checkSame(canvas, reference, "two textures and masks in turn");
    nano::check(canvas.statistics().submissions == 1, "one batch holds them all");
    nano::check(canvas.statistics().images == turns);
};

void checkCut(const Page& page,
              const Vector<MaskPlacement>& sprites,
              int canvasSide,
              const std::string& what,
              BlendMode mode,
              const CoverageLimits& limits = {})
{
    auto visible = Vector<MaskPlacement> {};

    for (const auto& sprite: sprites)
        if (auto part = visiblePart(sprite, page.side, canvasSide, canvasSide))
            visible.add(*part);

    auto prepare = [&](auto& canvas)
    {
        canvas.setFillColor(0.3, 0.7, 0.2, 0.8);
        canvas.fillRect({0, 0, canvasSide * 0.75, (double) canvasSide});
        canvas.setBlendMode(mode);
    };
    auto texture = textureOf(page);
    auto reference = ColorCanvas {canvasSide, canvasSide};
    auto canvas =
        ComputeColorCanvas {canvasSide, canvasSide, Backend::device, limits};
    prepare(reference);
    drawSprites(reference, page, visible, canvasSide);
    prepare(canvas);
    nano::check(canvas.drawTexels(texture, sprites));
    checkSame(canvas, reference, what);
}

auto tPlaces = nano::test("Canvas/Compute/quick/deviceTexelPlaces") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceTexelPlaces"))
        return;

    constexpr auto side = 64;
    constexpr auto canvasSide = 100;
    auto page = makePage(2, side);

    for (auto mode: {BlendMode::normal, BlendMode::sourceIn})
    {
        checkCut(page,
                 {{0, 0, 20, 20, -7, -9},
                  {5, 6, 30, 30, 85, -11},
                  {30, 30, 34, 34, -20, 80},
                  {10, 20, 40, 40, 75, 77}},
                 canvasSide,
                 "off every corner of the canvas",
                 mode);

        checkCut(page,
                 {{-5, -6, 20, 20, 3, 4},
                  {55, 50, 20, 30, 30, 5},
                  {64, 0, 5, 5, 60, 60},
                  {-9, 3, 9, 9, 70, 60},
                  {farthest, farthest, 9, 9, 40, 40},
                  {nearest, nearest, 9, 9, 40, 40},
                  {0, 0, 5, 5, 60, 80}},
                 canvasSide,
                 "sources beyond the texture",
                 mode);

        checkCut(page,
                 {{0, 0, 9, 9, farthest, farthest},
                  {0, 0, 9, 9, nearest, nearest},
                  {nearest, nearest, farthest, farthest, nearest, nearest},
                  {0, 0, 0, 5, 1, 1},
                  {0, 0, 5, -1, 1, 1},
                  {0, 0, nearest, nearest, 1, 1}},
                 canvasSide,
                 "nothing to draw",
                 mode);

        checkCut(page,
                 {{0, 0, farthest, farthest, 0, 0}},
                 canvasSide,
                 "texels without end",
                 mode);
        checkCut(page, {}, canvasSide, "no texels", mode);
    }
};

auto tLarge = nano::test("Canvas/Compute/quick/deviceTexelLarge") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceTexelLarge"))
        return;

    constexpr auto side = 600;
    constexpr auto small =
        CoverageLimits {.threadFuel = 700, .submissionFuel = 100000};
    auto page = makePage(6, side);

    for (auto mode: {BlendMode::normal, BlendMode::sourceIn})
    {
        checkCut(page, {{3, 5, side, side, 7, -2}}, side, "in tiles", mode);
        checkCut(
            page, {{3, 5, side, side, 7, -2}}, side, "in submissions", mode, small);
    }
};

auto tRefused = nano::test("Canvas/Compute/quick/deviceTexelRefusals") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceTexelRefusals"))
        return;

    auto sprites = Vector<MaskPlacement> {{0, 0, 9, 9, 0, 0}};
    auto texture = textureOf(makePage(1));
    auto masks = GPU::Device::shared().makeTexture(
        {.width = 16, .height = 16, .format = GPU::TextureFormat::R8Unorm});
    auto blank = bytesOf(ColorCanvas {width, height}.getBitmap());

    auto executor = ComputeColorCanvas {width, height, Backend::executor};
    nano::check(!executor.drawTexels(texture, sprites));
    nano::check(bytesOf(executor.getBitmap()) == blank);

    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    nano::check(!canvas.drawTexels(masks, sprites));
    nano::check(bytesOf(canvas.getBitmap()) == blank);
};

auto tShadows = nano::test("Canvas/Compute/quick/deviceTexelShadows") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceTexelShadows"))
        return;

    auto page = makePage(5);
    auto texture = textureOf(page);
    auto clipEllipse = Path {};
    clipEllipse.addEllipse({20, 10, 100, 80});

    for (auto blur: {0.0, 6.0})
    {
        auto sprites = Vector<MaskPlacement> {{10, 20, 40, 30, 50, 45}};
        auto reference = ColorCanvas {width, height};
        auto canvas = ComputeColorCanvas {width, height, Backend::device};
        auto prepare = [&](auto& canvasToUse)
        {
            drawBackdrop(canvasToUse);
            canvasToUse.setAlpha(0.8);
            canvasToUse.setShadow({5, -7}, blur, 0.1, 0.1, 0.2, 0.8);
            canvasToUse.clip(clipEllipse);
        };
        prepare(reference);
        drawSprites(reference, page, sprites);
        prepare(canvas);
        nano::check(canvas.drawTexels(texture, sprites));
        checkSame(canvas, reference, "an image with its shadow");
    }

    auto castFarAway = [](auto& canvas) { canvas.setShadow({3000, 0}, 2, 0, 0, 0); };
    checkSprites(castFarAway, doNothing, "overlapping texels above their shadow");
};

GPU::Texture makeTexelTarget()
{
    auto descriptor = GPU::TextureDescriptor {
        .width = width, .height = height, .renderTarget = true};
    return GPU::Device::shared().makeTexture(descriptor);
}

auto tInFrame = nano::test("Canvas/Compute/quick/deviceTexelsInFrame") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceTexelsInFrame"))
        return;

    constexpr auto steps = 5;
    auto expected = Vector<Vector<std::uint8_t>> {};
    auto shown = OwnedVector<GPU::Texture> {};
    auto reference = ColorCanvas {width, height};
    auto canvas = ComputeColorCanvas {width, height, Backend::device};

    for (auto step = 0; step < steps; ++step)
    {
        drawSprites(reference, makePage(step), scatter(30, step));
        expected.add(bytesOf(reference.getBitmap()));
        shown.createNew(makeTexelTarget());
    }

    auto texture = textureOf(makePage(0));

    auto showSteps = [&](GPU::Frame& frame)
    {
        for (auto step = 0; step < steps; ++step)
        {
            {
                auto pause = GPU::Frame::Pause {frame};
                texture.update(makePage(step).bytes.data());
                nano::check(canvas.drawTexels(texture, scatter(30, step)));
            }

            auto redirect = GPU::Frame::Redirect {frame, *shown[step], 1.f};
            canvas.drawInto(frame);
        }
    };
    Testing::runBareFrame(showSteps);

    for (auto step = 0; step < steps; ++step)
    {
        auto bytes = Vector<std::uint8_t> {};
        bytes.resize(4 * width * height);
        shown[step]->read(bytes.data());
        nano::check(bytes == expected[step],
                    "step " + std::to_string(step)
                        + " from the texels it was given");
    }

    nano::check(canvas.statistics().blockingWaits == 0);
};
} // namespace CanvasTexelTests
