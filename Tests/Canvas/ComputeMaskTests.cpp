#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/TestSupport/GPUReadback.h>

#include <limits>

using namespace CanvasTesting;

// Masks filled from a texture against the same shapes filled as paths by
// ColorCanvas, whose coverage the texture holds.
namespace CanvasMaskTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;
using CanvasGPU::MaskPlacement;

constexpr auto width = 160;
constexpr auto height = 120;
constexpr auto pageSide = 256;
constexpr std::uint8_t unusedTexel = 0xab;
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

Path ellipseIn(const Rect& rect)
{
    auto path = Path {};
    path.addEllipse(rect);
    return path;
}

GPU::Texture textureOf(const Vector<std::uint8_t>& texels, int side = pageSide)
{
    auto descriptor = GPU::TextureDescriptor {
        .width = side, .height = side, .format = GPU::TextureFormat::R8Unorm};
    return GPU::Device::shared().makeTexture(descriptor, texels.data());
}

// Coverage packed in rows, side by side, with other bytes around it.
struct Page
{
    Page() { texels.resize(pageSide * pageSide, unusedTexel); }

    MaskPlacement add(const Mask& mask)
    {
        auto box = PixelBox {mask.width, mask.height, 0, 0};

        for (auto y = 0; y < mask.height; ++y)
            for (auto x = 0; x < mask.width; ++x)
                if (mask.at(x, y) != 0)
                    box = {std::min(box.left, x),
                           std::min(box.top, y),
                           std::max(box.right, x + 1),
                           std::max(box.bottom, y + 1)};

        auto size = PixelBox {0, 0, box.right - box.left, box.bottom - box.top};

        if (nextLeft + size.right > pageSide)
        {
            nextLeft = 0;
            rowTop = nextRow;
        }

        nano::check(rowTop + size.bottom <= pageSide, "the page holds every mask");

        for (auto y = 0; y < size.bottom; ++y)
            for (auto x = 0; x < size.right; ++x)
                texels[(rowTop + y) * pageSide + nextLeft + x] =
                    mask.at(box.left + x, box.top + y);

        auto placed = MaskPlacement {
            nextLeft, rowTop, size.right, size.bottom, box.left, box.top};
        nextLeft += size.right;
        nextRow = std::max(nextRow, rowTop + size.bottom);
        return placed;
    }

    Vector<std::uint8_t> texels;
    int nextLeft = 0;
    int rowTop = 0;
    int nextRow = 0;
};

struct Shapes
{
    Vector<Path> paths;
    Vector<MaskPlacement> masks;
};

Mask coverageOf(const Path& path, int maskWidth = width, int maskHeight = height)
{
    auto canvas = AlphaCanvas {maskWidth, maskHeight};
    canvas.fill(path);
    return canvas.getMask();
}

// Ellipses of a glyph's size, many of them overlapping the ones before.
Shapes scatter(Page& page, int count, int seed)
{
    auto shapes = Shapes {};

    for (auto i = 0; i < count; ++i)
    {
        auto x = 4.3 + (i * 7 + seed * 31) % 137 + 0.17 * (i % 5);
        auto y = 3.6 + (i / 9 * 11 + seed * 17 + i % 3) % 97 + 0.23 * (i % 4);
        auto path = ellipseIn({x, y, 8.5 + i % 3, 12.25 - i % 4});
        shapes.masks.add(page.add(coverageOf(path)));
        shapes.paths.add(path);
    }

    return shapes;
}

template <typename CanvasType>
void drawBackdrop(CanvasType& canvas)
{
    canvas.setFillColor(0.9, 0.35, 0.1, 0.85);
    canvas.fillRect({0, 0, 90, 80});
    canvas.setFillColor(0.1, 0.5, 0.9, 0.6);
    canvas.fill(ellipseIn({40.5, 20.25, 110, 90}));
}

void fillAll(ColorCanvas& canvas, const Shapes& shapes)
{
    for (const auto& path: shapes.paths)
        canvas.fill(path);
}

void checkSame(const ComputeColorCanvas& canvas,
               const ColorCanvas& reference,
               const std::string& what)
{
    nano::check(bytesOf(canvas.getBitmap()) == bytesOf(reference.getBitmap()), what);
}

// `prepare` sets either canvas up before the fills, `finish` ends what it began.
template <typename Prepare, typename Finish>
void checkMasks(const Prepare& prepare,
                const Finish& finish,
                const std::string& what,
                const CoverageLimits& limits = {},
                int count = 60)
{
    auto page = Page {};
    auto shapes = scatter(page, count, 1);
    auto texture = textureOf(page.texels);
    auto reference = ColorCanvas {width, height};
    auto canvas = ComputeColorCanvas {width, height, Backend::device, limits};

    drawBackdrop(reference);
    prepare(reference);
    fillAll(reference, shapes);
    finish(reference);

    drawBackdrop(canvas);
    prepare(canvas);
    nano::check(canvas.fillMasks(texture, shapes.masks));
    finish(canvas);
    checkSame(canvas, reference, what);
}

auto doNothing = [](auto&) {};

auto tBlends = nano::test("Canvas/Compute/quick/deviceMaskBlends") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceMaskBlends"))
        return;

    for (auto mode: {BlendMode::normal,
                     BlendMode::copy,
                     BlendMode::clear,
                     BlendMode::multiply,
                     BlendMode::luminosity,
                     BlendMode::sourceIn,
                     BlendMode::destinationAtop,
                     BlendMode::plusLighter})
    {
        auto prepare = [&](auto& canvas)
        {
            canvas.setBlendMode(mode);
            canvas.setFillColor(0.2, 0.8, 0.45, 0.7);
            canvas.setAlpha(0.8);
        };
        checkMasks(prepare, doNothing, "blend mode " + std::to_string((int) mode));
    }
};

auto tClips = nano::test("Canvas/Compute/quick/deviceMaskClips") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceMaskClips"))
        return;

    auto clipRect = Path {};
    clipRect.addRect({20.4, 15.3, 100.5, 70.2});
    auto clipEllipse = ellipseIn({12.5, 8.25, 120, 90});

    auto toRect = [&](auto& canvas)
    {
        canvas.setFillColor(0.2, 0.1, 0.6, 0.6);
        canvas.clip(clipRect);
    };
    auto toEllipse = [&](auto& canvas)
    {
        canvas.setFillColor(0.7, 0.1, 0.6, 0.6);
        canvas.clip(clipEllipse);
    };
    auto toBothInLayer = [&](auto& canvas)
    {
        toRect(canvas);
        canvas.setAlpha(0.7);
        canvas.beginLayer({30, 10, 80, 95});
        toEllipse(canvas);
    };
    auto endLayer = [](auto& canvas) { canvas.endLayer(); };

    checkMasks(toRect, doNothing, "a rect clip");
    checkMasks(toEllipse, doNothing, "a path clip");
    checkMasks(toBothInLayer, endLayer, "both clips and a layer");
};

auto tPages = nano::test("Canvas/Compute/quick/deviceMaskPages") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceMaskPages"))
        return;

    constexpr auto pageCount = 2;
    constexpr auto calls = 6;
    auto textures = OwnedVector<GPU::Texture> {};
    auto shapes = Vector<Shapes> {};

    for (auto i = 0; i < pageCount; ++i)
    {
        auto page = Page {};
        shapes.add(scatter(page, 30, 3 + i));
        textures.createNew(textureOf(page.texels));
    }

    auto reference = ColorCanvas {width, height};
    auto canvas = ComputeColorCanvas {width, height, Backend::device};

    for (auto i = 0; i < calls; ++i)
    {
        auto page = i % pageCount;
        reference.setFillColor(0.15 * i, 0.5, 0.9 - 0.15 * i, 0.5);
        canvas.setFillColor(0.15 * i, 0.5, 0.9 - 0.15 * i, 0.5);
        fillAll(reference, shapes[page]);
        nano::check(canvas.fillMasks(*textures[page], shapes[page].masks));
    }

    checkSame(canvas, reference, "two textures in turn");
    nano::check(canvas.statistics().submissions == 1, "one batch holds both");
};

auto tManyMasks = nano::test("Canvas/Compute/quick/deviceMaskParts") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceMaskParts"))
        return;

    auto prepare = [](auto& canvas) { canvas.setFillColor(0.3, 0.6, 0.1, 0.4); };
    constexpr auto small =
        CoverageLimits {.threadFuel = 700, .submissionFuel = 20000};
    checkMasks(prepare, doNothing, "more than one plan holds", {}, 400);
    checkMasks(prepare, doNothing, "small submissions", small, 400);
};

// Fills opaque white, so that a pixel of the empty canvas becomes its coverage in
// every channel, and compares with the texels each mask is to show.
void checkPlaced(const Vector<std::uint8_t>& texels,
                 int side,
                 const Vector<MaskPlacement>& masks,
                 int canvasSide,
                 const std::string& what,
                 const CoverageLimits& limits = {})
{
    auto expected = Vector<std::uint8_t> {};
    expected.resize(4 * canvasSide * canvasSide, 0);

    for (auto y = 0; y < canvasSide; ++y)
        for (auto x = 0; x < canvasSide; ++x)
            for (const auto& mask: masks)
            {
                auto column = (std::int64_t) x - mask.left;
                auto row = (std::int64_t) y - mask.top;
                auto u = column + mask.sourceLeft;
                auto v = row + mask.sourceTop;

                if (column < 0 || row < 0 || column >= mask.width
                    || row >= mask.height || u < 0 || v < 0 || u >= side
                    || v >= side)
                    continue;

                for (auto channel = 0; channel < 4; ++channel)
                    expected[4 * (y * canvasSide + x) + channel] =
                        texels[(int) (v * side + u)];
            }

    auto texture = textureOf(texels, side);
    auto canvas =
        ComputeColorCanvas {canvasSide, canvasSide, Backend::device, limits};
    canvas.setFillColor(1, 1, 1);
    nano::check(canvas.fillMasks(texture, masks));
    nano::check(bytesOf(canvas.getBitmap()) == expected, what);
}

Vector<std::uint8_t> patternOf(int side)
{
    auto texels = Vector<std::uint8_t> {};

    for (auto y = 0; y < side; ++y)
        for (auto x = 0; x < side; ++x)
            texels.add((std::uint8_t) (x + 37 * y));

    return texels;
}

auto tPlaces = nano::test("Canvas/Compute/quick/deviceMaskPlaces") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceMaskPlaces"))
        return;

    constexpr auto side = 64;
    constexpr auto canvasSide = 100;
    auto texels = patternOf(side);
    auto everywhere = MaskPlacement {0, 0, farthest, farthest, 0, 0};

    checkPlaced(texels,
                side,
                {{0, 0, 20, 20, -7, -9},
                 {5, 6, 30, 30, 85, -11},
                 {30, 30, 34, 34, -20, 80},
                 {10, 20, 40, 40, 75, 77}},
                canvasSide,
                "off every corner of the canvas");

    checkPlaced(texels,
                side,
                {{-5, -6, 20, 20, 3, 4},
                 {55, 50, 20, 30, 30, 5},
                 {64, 0, 5, 5, 60, 60},
                 {-9, 3, 9, 9, 70, 60},
                 {farthest, farthest, 9, 9, 40, 40},
                 {nearest, nearest, 9, 9, 40, 40},
                 {0, 0, 5, 5, 60, 80}},
                canvasSide,
                "sources beyond the texture");

    checkPlaced(texels,
                side,
                {{0, 0, 9, 9, farthest, farthest},
                 {0, 0, 9, 9, nearest, nearest},
                 {nearest, nearest, farthest, farthest, nearest, nearest},
                 {0, 0, 0, 5, 1, 1},
                 {0, 0, 5, -1, 1, 1},
                 {0, 0, nearest, nearest, 1, 1}},
                canvasSide,
                "nothing to draw");

    checkPlaced(texels, side, {everywhere}, canvasSide, "a mask without end");
    checkPlaced(texels, side, {}, canvasSide, "no mask");
};

auto tLargeMask = nano::test("Canvas/Compute/quick/deviceMaskLarge") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceMaskLarge"))
        return;

    constexpr auto side = 600;
    constexpr auto small =
        CoverageLimits {.threadFuel = 700, .submissionFuel = 100000};
    auto texels = patternOf(side);
    auto mask = MaskPlacement {3, 5, side, side, 7, -2};
    checkPlaced(texels, side, {mask}, side, "a mask in tiles");
    checkPlaced(texels, side, {mask}, side, "a mask in submissions", small);
};

auto tRefused = nano::test("Canvas/Compute/quick/deviceMaskRefusals") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceMaskRefusals"))
        return;

    auto masks = Vector<MaskPlacement> {{0, 0, 9, 9, 0, 0}};
    auto texture = textureOf(patternOf(pageSide));
    auto colours = GPU::Device::shared().makeTexture({.width = 16, .height = 16});
    auto blank = bytesOf(ColorCanvas {width, height}.getBitmap());

    auto executor = ComputeColorCanvas {width, height, Backend::executor};
    nano::check(!executor.fillMasks(texture, masks));
    nano::check(bytesOf(executor.getBitmap()) == blank);

    auto canvas = ComputeColorCanvas {width, height, Backend::device};
    nano::check(!canvas.fillMasks(colours, masks));
    nano::check(bytesOf(canvas.getBitmap()) == blank);
};

auto tShadows = nano::test("Canvas/Compute/quick/deviceMaskShadows") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceMaskShadows"))
        return;

    auto page = Page {};
    auto path = ellipseIn({50.3, 40.6, 31.5, 22.25});
    auto masks = Vector<MaskPlacement> {page.add(coverageOf(path))};
    auto texture = textureOf(page.texels);
    auto reference = ColorCanvas {width, height};
    auto canvas = ComputeColorCanvas {width, height, Backend::device};

    auto prepare = [](auto& canvasToUse)
    {
        drawBackdrop(canvasToUse);
        canvasToUse.setFillColor(0.2, 0.8, 0.3, 0.6);
        canvasToUse.setShadow({5, -7}, 6, 0.1, 0.1, 0.2, 0.8);
        canvasToUse.clip(ellipseIn({20, 10, 100, 80}));
    };
    prepare(reference);
    reference.fill(path);
    prepare(canvas);
    nano::check(canvas.fillMasks(texture, masks));
    checkSame(canvas, reference, "one mask with its shadow");

    auto castFarAway = [](auto& canvasToUse)
    {
        canvasToUse.setFillColor(0.2, 0.8, 0.3, 0.6);
        canvasToUse.setShadow({3000, 0}, 2, 0, 0, 0);
    };
    checkMasks(castFarAway, doNothing, "overlapping masks above their shadow");
};

GPU::Texture makeMaskTarget()
{
    auto descriptor = GPU::TextureDescriptor {
        .width = width, .height = height, .renderTarget = true};
    return GPU::Device::shared().makeTexture(descriptor);
}

Vector<std::uint8_t> bytesShown(const GPU::Texture& texture)
{
    auto bytes = Vector<std::uint8_t> {};
    bytes.resize(4 * width * height);
    texture.read(bytes.data());
    return bytes;
}

auto tInFrame = nano::test("Canvas/Compute/quick/deviceMasksInFrame") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceMasksInFrame"))
        return;

    constexpr auto steps = 5;
    auto pages = Vector<Page> {};
    auto shapes = Vector<Shapes> {};
    auto expected = Vector<Vector<std::uint8_t>> {};
    auto shown = OwnedVector<GPU::Texture> {};
    auto reference = ColorCanvas {width, height};
    auto canvas = ComputeColorCanvas {width, height, Backend::device};

    auto setColour = [](auto& canvasToUse, int step)
    { canvasToUse.setFillColor(0.2 * step, 0.5, 1 - 0.2 * step, 0.7); };

    for (auto step = 0; step < steps; ++step)
    {
        auto page = Page {};
        shapes.add(scatter(page, 40, step));
        pages.add(page);
        setColour(reference, step);
        fillAll(reference, shapes[step]);
        expected.add(bytesOf(reference.getBitmap()));
        shown.createNew(makeMaskTarget());
    }

    auto texture = textureOf(pages[0].texels);

    auto showSteps = [&](GPU::Frame& frame)
    {
        for (auto step = 0; step < steps; ++step)
        {
            {
                auto pause = GPU::Frame::Pause {frame};
                texture.update(pages[step].texels.data());
                setColour(canvas, step);
                nano::check(canvas.fillMasks(texture, shapes[step].masks));
            }

            auto redirect = GPU::Frame::Redirect {frame, *shown[step], 1.f};
            canvas.drawInto(frame);
        }
    };
    Testing::runBareFrame(showSteps);

    for (auto step = 0; step < steps; ++step)
        nano::check(bytesShown(*shown[step]) == expected[step],
                    "step " + std::to_string(step)
                        + " from the texels it was given");

    nano::check(canvas.statistics().blockingWaits == 0);
};
} // namespace CanvasMaskTests
