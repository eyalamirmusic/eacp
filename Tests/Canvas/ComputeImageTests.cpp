#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/Core/Utils/Random.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

using namespace CanvasTesting;

namespace ComputeImageTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;

constexpr auto blendModeCount = 28;

bool canRun(const std::string& test, Backend backend)
{
    if (backend == Backend::device && !ComputeCanvas::hasDevice())
    {
        reportSkipped(test, "no GPU adapter");
        return false;
    }

    if (backend == Backend::device)
        CanvasComputeCommon::requireAdapter();

    return true;
}

enum class SceneSet
{
    quick,
    full
};

CoverageLimits tightLimits()
{
    auto limits = CoverageLimits {};
    limits.threadFuel = 512;
    limits.submissionFuel = 4096;
    limits.clipSlotWords = 4096;
    return limits;
}

struct Comparison
{
    explicit Comparison(Backend backendToUse, const CoverageLimits& limitsToUse = {})
        : backend(backendToUse)
        , limits(limitsToUse)
    {
    }

    // `draw(canvas)` returns whether every image was drawn.
    template <typename Draw>
    void check(const std::string& name, int width, int height, const Draw& draw)
    {
        auto expected = ColorCanvas {width, height};
        auto canvas = ComputeColorCanvas {width, height, backend, limits};
        nano::check(draw(expected), name + ": eacp-canvas draws it");
        nano::check(draw(canvas), name + ": the compute canvas draws it");

        const auto& wanted = expected.getBitmap().pixels;
        const auto bitmap = canvas.getBitmap();
        auto differing = 0;

        for (auto i = 0; i < wanted.size(); ++i)
            differing += bitmap.pixels[i] == wanted[i] ? 0 : 1;

        ++scenes;
        identical += differing == 0 ? 1 : 0;
        images += canvas.statistics().images;
        mostSubmissions = std::max(mostSubmissions, canvas.statistics().submissions);

        if (differing != 0 && firstDifference.empty())
            firstDifference =
                Strings::format("{} differs at {} pixels", name, differing);
    }

    void report(const std::string& test) const
    {
        Console::print(
            Strings::format("[exact] {}: {} of {} identical, {} images {}",
                            test,
                            identical,
                            scenes,
                            images,
                            firstDifference));
        nano::check(images > 0, "images are drawn");
        nano::check(identical == scenes, "every scene is identical");
    }

    Backend backend;
    CoverageLimits limits;
    int scenes = 0;
    int identical = 0;
    int images = 0;
    int mostSubmissions = 0;
    std::string firstDifference;
};

template <typename CanvasType>
void paintBackdrop(CanvasType& canvas)
{
    canvas.setFillColor(0.9, 0.3, 0.1);
    canvas.fillRect({0.0, 0.0, 14.0, 40.0});
    canvas.setFillColor(0.1, 0.5, 0.8, 0.45);
    canvas.fillRect({9.0, 0.0, 14.0, 40.0});
}

Path ellipseIn(const Rect& bounds)
{
    auto path = Path {};
    path.addEllipse(bounds);
    return path;
}

Path rectPath(const Rect& rect)
{
    auto path = Path {};
    path.addRect(rect);
    return path;
}

// (x, y) to (a x + c y, b x + d y), but for one point that stays where it is.
Transform around(const Point& still, double a, double b, double c, double d)
{
    return {a,
            b,
            c,
            d,
            still.x - a * still.x - c * still.y,
            still.y - b * still.x - d * still.y};
}

Transform rotatedAround(const Point& still, double degrees)
{
    auto angle = degrees * std::numbers::pi / 180.0;
    return around(
        still, std::cos(angle), std::sin(angle), -std::sin(angle), std::cos(angle));
}

constexpr Interpolation everyQuality[] = {Interpolation::standard,
                                          Interpolation::none,
                                          Interpolation::low,
                                          Interpolation::medium,
                                          Interpolation::high};

std::string sceneName(const Rect& destination, Interpolation quality)
{
    return Strings::format("{} {} {} {} quality {}",
                           destination.x,
                           destination.y,
                           destination.width,
                           destination.height,
                           (int) quality);
}

// The quick scenes hold every pair of values of two dimensions, limits included.
bool isQuickNeighbour(int quality, int height, int destination, int clip)
{
    return clip == (quality + height + destination) % 3;
}

bool isQuickReduction(
    int reduction, bool isOpaque, int quality, int clip, bool isTight)
{
    return clip == (reduction / 2 + 2 * isOpaque + quality) % 3
           && isTight == ((reduction + isOpaque + 2 * quality) % 4 == 0);
}

bool isQuickTransform(
    int placing, bool isOpaque, int quality, int clip, bool isTight)
{
    return clip == (placing + quality) % 3
           && isOpaque == ((placing / 3 + quality) % 2 == 1)
           && isTight == (quality == placing % 5);
}

bool isQuickClip(int mode, int clip, int quality, bool isRotated, bool isTight)
{
    return quality == (mode + clip / 2 + isRotated) % 3
           && isTight == ((mode + clip + 2 * isRotated) % 4 == 0);
}

void checkNeighbours(const std::string& test, Backend backend, SceneSet scenes)
{
    if (!canRun(test, backend))
        return;

    auto comparison = Comparison {backend};

    auto compare = [&](const TestImage& image,
                       const Rect& destination,
                       Interpolation quality,
                       const auto& clipTo)
    {
        auto draw = [&](auto& canvas)
        {
            paintBackdrop(canvas);
            clipTo(canvas);
            canvas.setInterpolation(quality);
            return canvas.drawImage(image.view(), destination);
        };
        comparison.check(sceneName(destination, quality), 48, 60, draw);
    };
    auto unclipped = [](auto&) {};
    auto clippedToMiddle = [](auto& canvas)
    { canvas.clip(rectPath({11.0, 24.0, 13.0, 9.0})); };
    auto clippedToEllipse = [](auto& canvas)
    { canvas.clip(ellipseIn({7.5, 20.0, 22.0, 17.0})); };

    auto small = noiseImage(13, 11, 81u, false);
    constexpr Rect enlarged[] = {{2.0, 3.0, 26.0, 33.0},
                                 {1.3, 2.7, 40.9, 25.2},
                                 {5.25, 6.5, 13.0, 11.0},
                                 {-31.4, -20.7, 97.1, 88.3},
                                 {3.0, 4.0, 12.99, 10.98}};

    for (auto quality: everyQuality)
        for (const auto& destination: enlarged)
        {
            compare(small, destination, quality, unclipped);
            compare(small, destination, quality, clippedToEllipse);
        }

    for (auto quality: {Interpolation::standard,
                        Interpolation::low,
                        Interpolation::medium,
                        Interpolation::high})
        for (auto heightIndex = 0; auto height: {49, 98, 103, 96})
        {
            auto image = noiseImage(80, height, 82u + (unsigned) height, false);
            auto half = Rect {4.0, 5.0, 40.0, height / 2.0};
            auto halfAcross = Rect {4.0, 5.0, 40.0, height * 0.55};
            auto fractional = Rect {2.3, 1.6, 33.7, 41.9};
            auto partlyOutside = Rect {-20.0, -30.0, 120.0, 140.0};
            auto farReduced = Rect {4.0, 5.0, 20.0, height / 4.0};
            auto farReducedAcross = Rect {4.2, 5.0, 11.0, 50.0};

            for (auto destinationIndex = 0;
                 const auto& destination: {half,
                                           halfAcross,
                                           fractional,
                                           partlyOutside,
                                           farReduced,
                                           farReducedAcross})
            {
                auto compareClip = [&](int clip, const auto& clipTo)
                {
                    if (scenes == SceneSet::full
                        || isQuickNeighbour(
                            (int) quality, heightIndex, destinationIndex, clip))
                        compare(image, destination, quality, clipTo);
                };
                compareClip(0, unclipped);
                compareClip(1, clippedToMiddle);
                compareClip(2, clippedToEllipse);
                ++destinationIndex;
            }

            ++heightIndex;
        }

    comparison.report(test);
}

void checkReductions(const std::string& test, Backend backend, SceneSet scenes)
{
    if (!canRun(test, backend))
        return;

    struct Reduction
    {
        const char* name;
        int width;
        int height;
        Rect destination;
    };
    const Reduction reductions[] = {
        {"halved", 64, 48, {4.0, 5.0, 32.0, 24.0}},
        {"halved between pixels", 64, 48, {4.3, 5.6, 32.0, 24.0}},
        {"to a third", 90, 75, {4.0, 5.0, 30.0, 25.0}},
        {"by no whole number", 71, 59, {3.4, 6.7, 29.3, 41.9}},
        {"barely", 40, 38, {3.0, 4.0, 39.0, 37.4}},
        {"across alone", 80, 30, {2.0, 3.0, 33.0, 30.0}},
        {"across while enlarged down", 80, 13, {2.0, 3.0, 33.0, 40.0}},
        {"down alone", 30, 80, {2.0, 3.0, 30.0, 33.0}},
        {"down while enlarged across", 13, 80, {2.0, 3.0, 40.0, 33.0}},
        {"to one sample", 50, 40, {8.0, 9.0, 1.0, 1.0}},
        {"to a part of a pixel", 50, 40, {8.2, 9.3, 0.5, 0.4}},
        {"to two samples", 50, 40, {8.0, 9.0, 2.0, 1.7}},
        {"from a long row", 70000, 3, {3.0, 4.0, 5.5, 2.0}},
        {"from a long column", 3, 70000, {3.0, 4.0, 2.0, 5.5}},
        {"partly outside", 200, 160, {-30.0, -25.0, 110.0, 95.0}}};

    auto middle = [](auto& canvas)
    { canvas.clip(rectPath({9.0, 14.0, 17.0, 11.0})); };
    auto ellipse = [](auto& canvas)
    { canvas.clip(ellipseIn({3.5, 6.0, 30.0, 27.0})); };
    auto unclipped = [](auto&) {};

    auto checkAll = [&](Comparison& comparison, bool isTight)
    {
        for (auto index = 0; const auto& reduction: reductions)
        {
            for (auto isOpaque: {true, false})
            {
                auto image =
                    noiseImage(reduction.width, reduction.height, 91u, isOpaque);
                auto compare =
                    [&](Interpolation quality, int clip, const auto& clipTo)
                {
                    if (scenes == SceneSet::quick
                        && !isQuickReduction(
                            index, isOpaque, (int) quality, clip, isTight))
                        return;

                    auto draw = [&](auto& canvas)
                    {
                        paintBackdrop(canvas);
                        canvas.setInterpolation(quality);
                        canvas.save();
                        clipTo(canvas);
                        return canvas.drawImage(image.view(), reduction.destination);
                    };
                    auto name = Strings::format("{} quality {}{}",
                                                reduction.name,
                                                (int) quality,
                                                isOpaque ? " opaque" : "");
                    comparison.check(name, 48, 52, draw);
                };

                for (auto quality: {Interpolation::medium, Interpolation::high})
                {
                    compare(quality, 0, unclipped);
                    compare(quality, 1, middle);
                    compare(quality, 2, ellipse);
                }
            }

            ++index;
        }
    };
    auto comparison = Comparison {backend};
    checkAll(comparison, false);
    comparison.report(test);

    auto tight = Comparison {backend, tightLimits()};
    checkAll(tight, true);
    tight.report(test + " at tight limits");
    nano::check(tight.mostSubmissions > 3, "reductions are split");
}

void checkTransforms(const std::string& test, Backend backend, SceneSet scenes)
{
    if (!canRun(test, backend))
        return;

    struct Placing
    {
        const char* name;
        int width;
        int height;
        Rect destination;
        Transform transform;
    };
    constexpr auto middle = Point {24.0, 26.0};
    constexpr auto between = Point {24.3, 25.6};
    constexpr auto unscaled = Rect {17.0, 18.0, 14.0, 17.0};
    constexpr auto enlarged = Rect {10.2, 12.7, 27.1, 26.4};
    constexpr auto degenerate = 1.0e-9;
    const Placing placings[] = {
        {"rotated", 14, 17, enlarged, rotatedAround(middle, 27.0)},
        {"rotated unscaled", 14, 17, unscaled, rotatedAround(middle, -63.0)},
        {"rotated reduced", 61, 53, enlarged, rotatedAround(middle, 141.0)},
        {"rotated far reduced", 190, 170, enlarged, rotatedAround(middle, 8.0)},
        {"turned by nearly nothing", 14, 17, enlarged, rotatedAround(middle, 1e-7)},
        {"sheared across", 14, 17, enlarged, around(middle, 1.0, 0.0, 0.6, 1.0)},
        {"sheared unscaled", 14, 17, unscaled, around(middle, 1.0, 0.0, 1.0, 1.0)},
        {"sheared down", 61, 53, enlarged, around(between, 1.0, -0.8, 0.0, 1.0)},
        {"sheared both ways", 30, 9, enlarged, around(between, 0.7, 0.4, 0.9, 1.3)},
        {"mirrored across", 14, 17, unscaled, around(middle, -1.0, 0.0, 0.0, 1.0)},
        {"mirrored down", 14, 17, unscaled, around(between, 1.0, 0.0, 0.0, -1.0)},
        {"mirrored both ways", 14, 17, enlarged, around(middle, -1, 0.0, 0.0, -1)},
        {"mirrored reduced", 61, 53, enlarged, around(between, -1.0, 0.0, 0.0, 1.0)},
        {"turned left", 14, 17, unscaled, around(middle, 0.0, 1.0, -1.0, 0.0)},
        {"turned right", 14, 17, enlarged, around(between, 0.0, -1.0, 1.0, 0.0)},
        {"turned and mirrored", 61, 53, enlarged, around(middle, 0.0, 1, 1, 0.0)},
        {"turned by cosines", 14, 17, unscaled, rotatedAround(middle, 90.0)},
        {"half turned by cosines", 14, 17, unscaled, rotatedAround(middle, 180.0)},
        {"thinner than a pixel",
         40,
         30,
         {4.0, 25.8, 40.0, 0.4},
         rotatedAround(middle, 33.0)},
        {"smaller than a pixel",
         9,
         8,
         {23.7, 25.9, 0.5, 0.6},
         rotatedAround(middle, 20.0)},
        {"far larger than the canvas",
         50,
         40,
         {-900.0, -800.0, 2000.0, 1700.0},
         rotatedAround(middle, 50.0)},
        {"beside the canvas", 14, 17, unscaled, {0.6, 0.8, -0.8, 0.6, 300.0, 300.0}},
        {"nearly degenerate",
         600,
         500,
         enlarged,
         around(middle, 1.0, 0.0, 1.0, degenerate)},
        {"from a long row", 70000, 3, enlarged, rotatedAround(middle, 45.0)}};

    auto unclipped = [](auto&) {};
    auto inside = [](auto& canvas)
    { canvas.clip(rectPath({19.0, 21.0, 9.0, 7.0})); };
    auto ellipse = [](auto& canvas)
    { canvas.clip(ellipseIn({12.5, 11.0, 30.0, 27.0})); };

    auto checkAll = [&](Comparison& comparison, bool isTight)
    {
        for (auto index = 0; const auto& placing: placings)
        {
            for (auto isOpaque: {true, false})
            {
                auto image =
                    noiseImage(placing.width, placing.height, 101u, isOpaque);
                auto compare =
                    [&](Interpolation quality, int clip, const auto& clipTo)
                {
                    if (scenes == SceneSet::quick
                        && !isQuickTransform(
                            index, isOpaque, (int) quality, clip, isTight))
                        return;

                    auto draw = [&](auto& canvas)
                    {
                        paintBackdrop(canvas);
                        canvas.setInterpolation(quality);
                        clipTo(canvas);
                        return canvas.drawImage(
                            image.view(), placing.destination, placing.transform);
                    };
                    auto name = Strings::format("{} quality {}{}",
                                                placing.name,
                                                (int) quality,
                                                isOpaque ? " opaque" : "");
                    comparison.check(name, 48, 52, draw);
                };

                for (auto quality: everyQuality)
                {
                    compare(quality, 0, unclipped);
                    compare(quality, 1, inside);
                    compare(quality, 2, ellipse);
                }
            }

            ++index;
        }
    };
    auto comparison = Comparison {backend};
    checkAll(comparison, false);

    auto image = noiseImage(13, 11, 102u, false);
    auto drawMoved = [&](auto& canvas)
    {
        paintBackdrop(canvas);
        return canvas.drawImage(
            image.view(), {2.0, 3.0, 13.0, 11.0}, {1.5, 0.0, 0.0, 2.0, 4.25, 3.0});
    };
    comparison.check("moved and scaled alone", 48, 52, drawMoved);
    comparison.report(test);

    auto tight = Comparison {backend, tightLimits()};
    checkAll(tight, true);
    tight.report(test + " at tight limits");
}

void checkPlacement(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto comparison = Comparison {backend};
    auto opaque = noiseImage(13, 11, 7u, true);
    auto translucent = noiseImage(13, 11, 8u, false);

    constexpr Rect destinations[] = {{5.0, 6.0, 13.0, 11.0},
                                     {5.25, 6.5, 13.0, 11.0},
                                     {-4.0, -3.0, 13.0, 11.0},
                                     {27.0, 31.0, 13.0, 11.0},
                                     {2.0, 3.0, 26.0, 33.0},
                                     {1.3, 2.7, 30.9, 25.2},
                                     {4.0, 4.0, 5.0, 3.0},
                                     {4.6, 4.2, 5.7, 6.1},
                                     {8.0, 8.0, 1.0, 1.0},
                                     {8.3, 8.2, 0.4, 0.5},
                                     {8.7, 8.6, 0.9, 20.0},
                                     {-300.0, -200.0, 700.0, 500.0},
                                     {60.0, 60.0, 5.0, 5.0}};

    for (auto quality: {Interpolation::none, Interpolation::low})
        for (const auto& destination: destinations)
            for (const auto* image: {&opaque, &translucent})
            {
                auto draw = [&](auto& canvas)
                {
                    paintBackdrop(canvas);
                    canvas.setInterpolation(quality);
                    return canvas.drawImage(image->view(), destination);
                };
                comparison.check(sceneName(destination, quality), 32, 40, draw);
            }

    for (auto quality: everyQuality)
    {
        auto draw = [&](auto& canvas)
        {
            paintBackdrop(canvas);
            canvas.setInterpolation(quality);
            return canvas.drawImage(translucent.view(), {5.0, 6.0, 13.0, 11.0});
        };
        comparison.check("unscaled at whole pixels", 32, 40, draw);
    }

    auto large = rampImage(300, 200);
    auto padded = large.view();
    padded.width = 170;
    auto drawPart = [&](auto& canvas)
    {
        canvas.setInterpolation(Interpolation::none);
        return canvas.drawImage(padded, {3.0, 2.0, 25.0, 31.0});
    };
    comparison.check("columns past the view", 32, 40, drawPart);

    auto surroundings = noiseImage(90, 60, 33u, false);
    auto inner = surroundings.view();
    inner.pixels += 11 * inner.bytesPerRow + 17 * 4;
    inner.width = 52;
    inner.height = 44;

    for (auto quality: everyQuality)
        for (auto degrees: {0.0, 33.0})
            for (const auto& destination:
                 {Rect {-9.0, -2.0, 52.0, 44.0}, Rect {3.0, 6.0, 26.0, 22.0}})
            {
                auto drawClipped = [&](auto& canvas)
                {
                    paintBackdrop(canvas);
                    canvas.setInterpolation(quality);
                    canvas.clip(rectPath({11.0, 13.0, 9.0, 8.0}));
                    return canvas.drawImage(
                        inner, destination, rotatedAround({16.0, 17.0}, degrees));
                };
                auto name =
                    Strings::format("clipped within a larger image, {} at {}",
                                    sceneName(destination, quality),
                                    degrees);
                comparison.check(name, 32, 40, drawClipped);
            }

    comparison.report(test);
}

void checkBlends(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto comparison = Comparison {backend};
    auto image = noiseImage(20, 18, 21u, false);
    constexpr auto cellWidth = 32.0;
    constexpr auto cellHeight = 28.0;

    struct Placing
    {
        const char* name;
        bool isWhole;
        Interpolation quality;
        double degrees = 0.0;
    };
    constexpr Placing placings[] = {{"whole", true, Interpolation::none},
                                    {"scaled", false, Interpolation::none},
                                    {"mixed", false, Interpolation::low},
                                    {"rotated", true, Interpolation::low, 24.0},
                                    {"half turned", true, Interpolation::none, 180}};

    for (auto alpha: {1.0, 0.6})
        for (const auto& placing: placings)
            for (auto hasSoftClip: {true, false})
            {
                auto drawInCell = [&](auto& canvas, int mode)
                {
                    auto x = cellWidth * mode;
                    canvas.setFillColor(0.9, 0.3, 0.1);
                    canvas.fillRect({x, 0.0, 14.0, cellHeight});
                    canvas.setFillColor(0.1, 0.5, 0.8, 0.45);
                    canvas.fillRect({x + 9.0, 0.0, 14.0, cellHeight});
                    canvas.save();

                    if (hasSoftClip)
                        canvas.clip(ellipseIn({x + 2.5, 1.0, 27.0, 23.0}));

                    canvas.setBlendMode(*blendModeNamed(mode));
                    canvas.setAlpha(alpha);
                    auto destination = placing.isWhole
                                           ? Rect {x + 4.0, 3.0, 20.0, 18.0}
                                           : Rect {x + 4.4, 2.3, 21.0, 19.5};
                    auto transform =
                        placing.degrees == 0.0
                            ? Transform {}
                            : rotatedAround({x + 14.0, 12.0}, placing.degrees);
                    auto drawn =
                        canvas.drawImage(image.view(), destination, transform);
                    canvas.restore();
                    return drawn;
                };
                auto drawEveryMode = [&](auto& canvas)
                {
                    canvas.setInterpolation(placing.quality);
                    auto drawn = true;

                    for (auto mode = 0; mode < blendModeCount; ++mode)
                        drawn = drawInCell(canvas, mode) && drawn;

                    return drawn;
                };
                auto name = Strings::format("alpha {} {} {}",
                                            alpha,
                                            placing.name,
                                            hasSoftClip ? "through an ellipse"
                                                        : "unclipped");
                comparison.check(name,
                                 (int) cellWidth * blendModeCount,
                                 (int) cellHeight,
                                 drawEveryMode);
            }

    comparison.report(test);
}

template <typename CanvasType, typename ClipTo>
bool drawClippedInLayers(CanvasType& canvas,
                         const TestImage& image,
                         BlendMode mode,
                         Interpolation quality,
                         const Transform& transform,
                         const ClipTo& clipTo)
{
    auto drawn = true;
    auto drawIn = [&](const Rect& destination)
    { drawn = canvas.drawImage(image.view(), destination, transform) && drawn; };
    paintBackdrop(canvas);
    canvas.setBlendMode(mode);
    canvas.setInterpolation(quality);
    canvas.save();
    clipTo(canvas);
    drawIn({3.0, 5.0, 24.0, 22.0});
    canvas.setAlpha(0.7);
    canvas.beginLayer({4.0, 3.0, 25.0, 30.0});
    drawIn({1.0, 2.0, 24.0, 22.0});
    canvas.setBlendMode(mode);
    clipTo(canvas);
    drawIn({6.4, 9.1, 17.0, 26.0});
    canvas.beginLayer();
    drawIn({2.0, 12.0, 24.0, 22.0});
    canvas.endLayer();
    canvas.endLayer();
    canvas.restore();
    drawIn({20.0, 28.0, 8.0, 7.5});
    return drawn;
}

void checkClipsAndLayers(const std::string& test, Backend backend, SceneSet scenes)
{
    if (!canRun(test, backend))
        return;

    auto image = noiseImage(24, 22, 31u, false);
    auto unclipped = [](auto&) {};
    auto wholeRect = [](auto& canvas)
    { canvas.clip(rectPath({5.0, 7.0, 18.0, 21.0})); };
    auto partialRect = [](auto& canvas)
    { canvas.clip(rectPath({5.3, 7.6, 18.2, 20.7})); };
    auto ellipse = [](auto& canvas)
    { canvas.clip(ellipseIn({4.0, 4.5, 23.0, 27.0})); };
    auto both = [&](auto& canvas)
    {
        partialRect(canvas);
        ellipse(canvas);
    };
    auto nothing = [](auto& canvas)
    { canvas.clip(rectPath({90.0, 90.0, 5.0, 5.0})); };

    auto comparison = Comparison {backend};

    auto checkAll = [&](Comparison& each, bool isTight)
    {
        for (auto modeIndex = 0; auto mode: {BlendMode::normal,
                                             BlendMode::copy,
                                             BlendMode::destinationAtop,
                                             BlendMode::sourceIn,
                                             BlendMode::softLight,
                                             BlendMode::hue})
        {
            auto checkClip =
                [&](int clip, const std::string& name, const auto& clipTo)
            {
                auto checkQuality = [&](int qualityIndex,
                                        Interpolation quality,
                                        const Transform& transform)
                {
                    if (scenes == SceneSet::quick
                        && !isQuickClip(modeIndex,
                                        clip,
                                        qualityIndex,
                                        !transform.isIdentity(),
                                        isTight))
                        return;

                    auto draw = [&](auto& canvas)
                    {
                        return drawClippedInLayers(
                            canvas, image, mode, quality, transform, clipTo);
                    };
                    auto scene =
                        Strings::format("{} mode {} quality {}{}",
                                        name,
                                        (int) mode,
                                        (int) quality,
                                        transform.isIdentity() ? "" : " rotated");
                    each.check(scene, 32, 40, draw);
                };

                for (auto index = 0;
                     auto quality:
                     {Interpolation::none, Interpolation::low, Interpolation::high})
                {
                    checkQuality(index, quality, {});
                    checkQuality(index, quality, rotatedAround({16.0, 20.0}, 35.0));
                    ++index;
                }
            };
            checkClip(0, "unclipped", unclipped);
            checkClip(1, "whole rect", wholeRect);
            checkClip(2, "partial rect", partialRect);
            checkClip(3, "ellipse", ellipse);
            checkClip(4, "rect and ellipse", both);
            checkClip(5, "empty", nothing);
            ++modeIndex;
        }
    };
    checkAll(comparison, false);
    comparison.report(test);

    auto tight = Comparison {backend, tightLimits()};
    checkAll(tight, true);
    tight.report(test + " at tight limits");
}

void checkBeyondOneDispatch(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto image = noiseImage(2100, 1010, 41u, false);
    auto isSplit = 2100 * 1010 > (1 << 21);
    nano::check(isSplit, "the image takes two dispatches");

    auto draw = [&](auto& canvas)
    {
        canvas.setFillColor(0.2, 0.6, 0.4, 0.8);
        canvas.fillRect({100.0, 100.0, 1500.0, 700.0});
        return canvas.drawImage(image.view(), {0.0, 0.0, 2100.0, 1010.0});
    };
    auto small = noiseImage(300, 170, 42u, false);
    auto drawEnlarged = [&](auto& canvas)
    { return canvas.drawImage(small.view(), {0.0, 0.0, 2100.0, 1010.0}); };
    auto drawReduced = [&](Interpolation quality, const Rect& destination)
    {
        return [&image, quality, destination](auto& canvas)
        {
            canvas.setInterpolation(quality);
            return canvas.drawImage(image.view(), destination);
        };
    };
    auto drawHalved = drawReduced(Interpolation::medium, {0.0, 0.0, 1050.0, 505.0});
    auto drawNarrower = drawReduced(Interpolation::high, {3.3, 2.6, 2080.0, 1000.0});
    auto drawRotated = [&](auto& canvas)
    {
        canvas.setInterpolation(Interpolation::medium);
        auto transform = rotatedAround({1050.0, 505.0}, 11.0);
        return canvas.drawImage(
            image.view(), {-20.0, -300.0, 2080.0, 1600.0}, transform);
    };
    auto comparison = Comparison {backend};
    comparison.check("rotated beyond a dispatch", 2100, 1010, drawRotated);
    comparison.check("larger than a dispatch", 2100, 1010, draw);
    comparison.check("enlarged beyond a dispatch", 2100, 1010, drawEnlarged);
    comparison.check("halved", 2100, 1010, drawHalved);
    comparison.check(
        "reduced beyond a dispatch and a submission", 2100, 1010, drawNarrower);

    auto limits = CoverageLimits {};
    limits.submissionFuel = 1 << 20;
    auto inParts = Comparison {backend, limits};
    inParts.check("rotated in parts", 2100, 1010, drawRotated);
    nano::check(inParts.mostSubmissions > 2, "the rotated image is split");
    inParts.check("larger than a submission", 2100, 1010, draw);
    inParts.check("enlarged beyond a submission", 2100, 1010, drawEnlarged);
    inParts.check("halved in parts", 2100, 1010, drawHalved);
    inParts.check("reduced in parts", 2100, 1010, drawNarrower);
    nano::check(inParts.mostSubmissions > 8, "the reductions are split");
    comparison.report(test);
    inParts.report(test + " in parts");
}

// Noise whose rows repeat, quicker to make than as much noise.
TestImage repeatedNoise(int width, int height)
{
    constexpr auto distinctRows = 61;
    auto noise = noiseImage(width, distinctRows, 63u, false);
    auto image = TestImage {width, height};
    auto rowBytes = width * 4;
    image.bytes.resize(rowBytes * height);

    for (auto row = 0; row < height; ++row)
        std::memcpy(image.bytes.data() + row * rowBytes,
                    noise.bytes.data() + row % distinctRows * rowBytes,
                    (std::size_t) rowBytes);

    return image;
}

void checkSparseSamples(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto comparison = Comparison {backend};
    auto unclipped = [](auto&) {};
    auto clippedToRect = [](auto& canvas)
    { canvas.clip(rectPath({11.0, 14.0, 13.0, 9.0})); };
    auto clippedToEllipse = [](auto& canvas)
    { canvas.clip(ellipseIn({7.5, 10.0, 27.0, 31.0})); };

    auto surroundings = noiseImage(1000, 700, 61u, false);
    auto inner = surroundings.view();
    inner.pixels += 23 * inner.bytesPerRow + 41 * 4;
    inner.width = 903;
    inner.height = 607;

    constexpr Rect destinations[] = {{4.0, 5.0, 31.0, 27.0},
                                     {3.3, 5.6, 30.4, 41.7},
                                     {-9.6, -7.3, 71.2, 66.6},
                                     {-100.3, -90.7, 258.0, 173.4},
                                     {-101.0, -90.0, 451.5, 303.5},
                                     {-100.4, -90.2, 610.3, 410.7},
                                     {2.0, -300.0, 30.0, 607.0},
                                     {-400.0, 3.0, 903.0, 30.0},
                                     {8.3, 9.2, 0.4, 0.5}};

    for (auto quality:
         {Interpolation::standard, Interpolation::none, Interpolation::low})
        for (const auto& destination: destinations)
        {
            auto compare = [&](const ImageView& image, const auto& clipTo)
            {
                auto draw = [&](auto& canvas)
                {
                    paintBackdrop(canvas);
                    canvas.setInterpolation(quality);
                    clipTo(canvas);
                    return canvas.drawImage(image, destination);
                };
                comparison.check(sceneName(destination, quality), 48, 60, draw);
            };
            compare(surroundings.view(), unclipped);
            compare(inner, unclipped);
            compare(inner, clippedToRect);
            compare(inner, clippedToEllipse);
        }

    comparison.report(test);
}

void checkBeyondLargestPixels(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto comparison = Comparison {backend};
    auto image = repeatedNoise(1 << 14, 1 << 12);

    for (auto quality: {Interpolation::none, Interpolation::low})
        for (const auto& destination:
             {Rect {4.0, 5.0, 40.0, 30.0}, Rect {-3000.3, -900.6, 6144.0, 1536.0}})
        {
            auto draw = [&](auto& canvas)
            {
                paintBackdrop(canvas);
                canvas.setInterpolation(quality);
                return canvas.drawImage(image.view(), destination);
            };
            comparison.check(sceneName(destination, quality), 48, 60, draw);
        }

    comparison.report(test);
}

struct ShadowedPlacing
{
    const char* name;
    int width;
    int height;
    Rect destination;
    Interpolation quality;
    Transform transform;
};

struct ShadowSetting
{
    Point offset;
    double blur;
    double shadowAlpha;
    double globalAlpha;
};

constexpr auto shadowedWidth = 48;
constexpr auto shadowedHeight = 52;

template <typename CanvasType>
void setTestShadow(CanvasType& canvas, const ShadowSetting& shadow)
{
    canvas.setShadow(shadow.offset, shadow.blur, 0.2, 0.1, 0.6, shadow.shadowAlpha);
    canvas.setAlpha(shadow.globalAlpha);
}

std::string shadowSceneName(const ShadowedPlacing& placing,
                            const ShadowSetting& shadow,
                            const std::string& how)
{
    return Strings::format("{} offset {} {} blur {} alpha {} {}, {}",
                           placing.name,
                           shadow.offset.x,
                           shadow.offset.y,
                           shadow.blur,
                           shadow.shadowAlpha,
                           shadow.globalAlpha,
                           how);
}

void checkShadows(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    constexpr auto middle = Point {24.3, 25.6};
    constexpr auto whole = Rect {13.0, 14.0, 17.0, 19.0};
    constexpr auto fractional = Rect {13.4, 14.3, 17.0, 19.0};
    constexpr auto enlarged = Rect {9.3, 11.6, 27.4, 24.8};
    constexpr auto beyond = Rect {-31.4, -20.7, 97.1, 98.3};
    const auto tilted = rotatedAround(middle, 27.0);
    const auto sheared = around(middle, 1.0, 0.0, 0.4, 0.9);
    const auto mirrored = around(middle, -1.0, 0.0, 0.0, 1.0);

    using Quality = Interpolation;
    const ShadowedPlacing placings[] = {
        {"unscaled", 17, 19, whole, Quality::none, {}},
        {"unscaled between pixels", 17, 19, fractional, Quality::low, {}},
        {"enlarged by nearest", 11, 9, enlarged, Quality::none, {}},
        {"enlarged", 11, 9, enlarged, Quality::low, {}},
        {"larger than the canvas", 13, 11, beyond, Quality::low, {}},
        {"reduced by nearest", 80, 70, enlarged, Quality::none, {}},
        {"reduced at medium", 80, 70, enlarged, Quality::medium, {}},
        {"reduced at high", 34, 38, whole, Quality::high, {}},
        {"rotated", 17, 19, whole, Quality::low, tilted},
        {"rotated and reduced", 61, 53, enlarged, Quality::high, tilted},
        {"sheared", 17, 19, enlarged, Quality::none, sheared},
        {"mirrored", 17, 19, whole, Quality::medium, mirrored}};
    constexpr ShadowSetting shadows[] = {{{4.0, -3.0}, 0.0, 1.0, 1.0},
                                         {{-2.5, 5.3}, 0.0, 0.6, 0.7},
                                         {{3.0, -6.0}, 3.0, 0.55, 1.0},
                                         {{-7.4, 4.5}, 14.0, 0.8, 0.45}};

    auto unclipped = [](auto&) {};
    auto rect = [](auto& canvas) { canvas.clip(rectPath({15.0, 9.0, 19.0, 17.0})); };
    auto partialRect = [](auto& canvas)
    { canvas.clip(rectPath({15.3, 9.6, 19.2, 17.7})); };
    auto ellipse = [](auto& canvas)
    { canvas.clip(ellipseIn({7.5, 6.0, 29.0, 26.0})); };

    auto comparison = Comparison {backend};

    for (const auto& placing: placings)
    {
        auto image = noiseImage(placing.width, placing.height, 111u, false);

        for (const auto& shadow: shadows)
        {
            auto compare = [&](const std::string& clipName, const auto& clipTo)
            {
                auto draw = [&](auto& canvas)
                {
                    paintBackdrop(canvas);
                    clipTo(canvas);
                    canvas.setInterpolation(placing.quality);
                    setTestShadow(canvas, shadow);
                    return canvas.drawImage(
                        image.view(), placing.destination, placing.transform);
                };
                comparison.check(shadowSceneName(placing, shadow, clipName),
                                 shadowedWidth,
                                 shadowedHeight,
                                 draw);
            };
            compare("unclipped", unclipped);
            compare("rect", rect);
            compare("partial rect", partialRect);
            compare("ellipse", ellipse);
        }
    }

    comparison.report(test);
}

template <typename CanvasType>
bool drawShadowsInLayers(CanvasType& canvas,
                         const TestImage& image,
                         const ShadowSetting& shadow,
                         BlendMode mode,
                         const Transform& transform)
{
    auto drawn = true;
    auto drawIn = [&](const Rect& destination)
    { drawn = canvas.drawImage(image.view(), destination, transform) && drawn; };
    paintBackdrop(canvas);
    canvas.setInterpolation(Interpolation::low);
    setTestShadow(canvas, shadow);
    canvas.setBlendMode(mode);
    drawIn({3.0, 5.0, 14.0, 12.0});
    canvas.clip(ellipseIn({4.0, 4.5, 39.0, 41.0}));
    canvas.beginLayer({12.0, 9.0, 25.0, 30.0});
    setTestShadow(canvas, shadow);
    drawIn({14.0, 12.0, 14.0, 12.0});
    canvas.setBlendMode(mode);
    drawIn({19.4, 17.1, 16.0, 17.3});
    canvas.endLayer();
    drawIn({25.0, 29.0, 14.0, 12.0});
    return drawn;
}

void checkShadowBlends(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto image = noiseImage(14, 12, 112u, false);
    constexpr ShadowSetting shadows[] = {{{3.0, -4.0}, 0.0, 0.7, 1.0},
                                         {{-2.5, 3.4}, 5.0, 0.9, 0.6}};

    auto checkAll = [&](Comparison& comparison)
    {
        for (auto mode: {BlendMode::normal,
                         BlendMode::copy,
                         BlendMode::multiply,
                         BlendMode::sourceAtop,
                         BlendMode::destinationOver,
                         BlendMode::hue})
            for (const auto& shadow: shadows)
                for (auto degrees: {0.0, 35.0})
                {
                    auto transform = degrees == 0.0
                                         ? Transform {}
                                         : rotatedAround({24.0, 26.0}, degrees);
                    auto draw = [&](auto& canvas)
                    {
                        return drawShadowsInLayers(
                            canvas, image, shadow, mode, transform);
                    };
                    auto name = Strings::format("mode {} blur {} degrees {}",
                                                (int) mode,
                                                shadow.blur,
                                                degrees);
                    comparison.check(name, shadowedWidth, shadowedHeight, draw);
                }
    };
    auto comparison = Comparison {backend};
    checkAll(comparison);
    comparison.report(test);

    auto tight = Comparison {backend, tightLimits()};
    checkAll(tight);
    tight.report(test + " at tight limits");
    nano::check(tight.mostSubmissions > 3, "shadows are split");
}

void checkShadowExtremes(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto image = noiseImage(13, 11, 113u, false);
    auto comparison = Comparison {backend};

    auto compare = [&](const std::string& name,
                       const ShadowSetting& shadow,
                       const Rect& destination,
                       const Transform& transform)
    {
        auto draw = [&](auto& canvas)
        {
            paintBackdrop(canvas);
            setTestShadow(canvas, shadow);
            return canvas.drawImage(image.view(), destination, transform);
        };
        comparison.check(name, shadowedWidth, shadowedHeight, draw);
    };

    constexpr auto inside = Rect {13.0, 14.0, 13.0, 11.0};
    constexpr auto outside = Rect {-80.0, 90.0, 26.0, 22.0};
    constexpr auto overLargestBox = Rect {-9200.0, -200.0, 9400.0, 9400.0};
    constexpr auto mirrored = Transform {-1.0, 0.0, 0.0, 1.0, 48.0, 0.0};

    compare("invisible", {{3.0, 2.0}, 4.0, 0.0, 1.0}, inside, {});
    compare("faded away", {{3.0, 2.0}, 4.0, 0.05, 0.05}, inside, {});
    compare(
        "of an image off the canvas", {{95.0, -70.0}, 6.0, 0.9, 1.0}, outside, {});
    compare("of a mirrored image off the canvas",
            {{-95.0, -70.0}, 6.0, 0.9, 1.0},
            outside,
            mirrored);
    compare("off the canvas", {{500.0, 0.0}, 6.0, 0.9, 1.0}, inside, {});
    compare("beyond the largest box",
            {{9000.0, -9000.0}, 5.0, 0.9, 1.0},
            overLargestBox,
            {});
    compare("beyond the largest box, mirrored",
            {{-9000.0, -9000.0}, 5.0, 0.9, 1.0},
            overLargestBox,
            mirrored);
    comparison.report(test);
}

// Enlarged so that more than 16 rows of the image are above the clip and as many
// below, which is when rows are cropped. The first row of pixels in the clip mixes in
// a row of the image that only the box grown for the shadow keeps.
void checkShadowCrops(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto image = noiseImage(5, 48, 115u, false);
    auto comparison = Comparison {backend};

    constexpr Rect destinations[] = {{2.0, -84.0, 20.0, 192.0},
                                     {1.3, -85.1, 21.4, 187.3}};
    constexpr ShadowSetting shadows[] = {{{0.0, 0.0}, 0.0, 0.6, 1.0},
                                         {{5.0, 0.0}, 0.0, 0.6, 1.0},
                                         {{0.0, 6.0}, 0.0, 0.6, 1.0},
                                         {{0.0, -6.0}, 0.0, 0.6, 1.0},
                                         {{-4.0, 3.0}, 3.0, 0.8, 0.7}};

    for (const auto& destination: destinations)
        for (const auto& shadow: shadows)
        {
            auto draw = [&](auto& canvas)
            {
                canvas.clip(rectPath({4.0, 8.0, 15.0, 8.0}));
                canvas.setInterpolation(Interpolation::low);
                setTestShadow(canvas, shadow);
                return canvas.drawImage(image.view(), destination);
            };
            auto name = Strings::format("{} offset {} {} blur {}",
                                        sceneName(destination, Interpolation::low),
                                        shadow.offset.x,
                                        shadow.offset.y,
                                        shadow.blur);
            comparison.check(name, 24, 24, draw);
        }

    comparison.report(test);
}

void checkShadowBatch()
{
    auto image = noiseImage(9, 7, 114u, false);
    auto canvas = ComputeColorCanvas {64, 60, Backend::executor};
    canvas.setShadow({2.0, -3.0}, 2.0, 0.0, 0.0, 0.0, 0.5);
    auto drawn = 0;

    for (auto i = 0; i < 20; ++i)
        drawn += canvas.drawImage(image.view(), {i * 2.25, i * 2.1, 9.0, 7.0});

    nano::check(drawn == 20);
    canvas.getBitmap();
    nano::check(canvas.statistics().shadows == 20);
    nano::check(canvas.statistics().submissions == 1,
                "twenty shadowed images take one submission");
}

void checkRefusals(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto canvas = ComputeColorCanvas {32, 28, backend};
    auto image = noiseImage(10, 8, 51u, false);
    paintBackdrop(canvas);
    auto before = canvas.getBitmap().pixels;
    auto whole = Rect {4.0, 5.0, 10.0, 8.0};
    auto refused = [&](const ImageView& view,
                       const Rect& destination,
                       const Transform& transform = {})
    { return !canvas.drawImage(view, destination, transform); };

    auto viewOf = [&](int width, int height)
    { return ImageView {image.view().pixels, width, height, 4 * width}; };
    constexpr auto pastWidest = ComputeCanvas::largestWidth + 1;
    constexpr auto turned = Transform {0.0, 1.0, -1.0, 0.0, 20.0, 0.0};

    for (auto quality: {Interpolation::medium, Interpolation::high})
    {
        canvas.setInterpolation(quality);
        nano::check(refused(viewOf(pastWidest, 1), {4.0, 5.0, 9.0, 1.0}),
                    "reduced along more than largestWidth columns");
        nano::check(refused(viewOf(1, pastWidest), {4.0, 5.0, 1.0, 9.0}),
                    "reduced along more than largestWidth rows");
        nano::check(refused(viewOf(8000, 8000), {0.0, 0.0, 7200.0, 7200.0}),
                    "reduced to more than largestPixels");
        nano::check(refused(viewOf(pastWidest, 1), {4.0, 5.0, 9.0, 1.0}, turned),
                    "turned and reduced along more than largestWidth columns");
        nano::check(refused(viewOf(1, pastWidest), {4.0, 5.0, 1.0, 9.0}, turned),
                    "turned and reduced along more than largestWidth rows");
        nano::check(refused(viewOf(8000, 8000), {0.0, 0.0, 7200.0, 7200.0}, turned),
                    "turned and reduced to more than largestPixels");
    }

    constexpr auto infinity = std::numeric_limits<double>::infinity();
    constexpr auto notANumber = std::numeric_limits<double>::quiet_NaN();
    canvas.setInterpolation(Interpolation::none);
    nano::check(refused(image.view(), whole, {0.0, 0.0, 0.0, 0.0, 9.0, 9.0}),
                "scaled to nothing");
    nano::check(refused(image.view(), whole, {1.0, 0.0, 0.0, 0.0, 0.0, 9.0}),
                "scaled to a line");
    nano::check(refused(image.view(), whole, {1.0, 2.0, 2.0, 4.0, 0.0, 0.0}),
                "sheared to a line");
    nano::check(refused(image.view(), whole, {0.0, infinity, -1.0, 0.0, 9.0, 0.0}),
                "an infinite transform");
    nano::check(refused(image.view(), whole, {0.0, 1.0, -1.0, 0.0, notANumber, 0.0}),
                "a transform that is not a number");
    nano::check(refused({}, whole, turned), "no pixels to turn");
    nano::check(refused(image.view(), {4.0, 5.0, 0.0, 8.0}, turned),
                "no width to turn");
    nano::check(refused(viewOf(1 << 14, 1 << 12), whole, turned),
                "turned beyond largestPixels");

    canvas.save();
    canvas.setShadow({1.0, 1.0}, 2.0, 0.0, 0.0, 0.0, 0.5);
    nano::check(refused({}, whole), "no pixels to cast a shadow");
    nano::check(refused(viewOf(1 << 14, 1 << 12), whole, turned),
                "turned beyond largestPixels with a shadow");
    canvas.setInterpolation(Interpolation::high);
    nano::check(refused(viewOf(1 << 14, 1 << 12), whole),
                "averaged down from beyond largestPixels with a shadow");
    canvas.restore();
    nano::check(canvas.statistics().shadows == 0, "a refused image casts nothing");

    nano::check(refused({}, whole), "no pixels");
    nano::check(refused(image.view(), {4.0, 5.0, 0.0, 8.0}), "no width");
    nano::check(refused(image.view(), {4.0, 5.0, 10.0, -8.0}), "negative height");
    nano::check(refused(image.view(), {infinity, 5.0, 10.0, 8.0}), "not finite");

    for (auto quality: {Interpolation::medium, Interpolation::high})
    {
        canvas.setInterpolation(quality);
        nano::check(refused(viewOf(1 << 14, 1 << 12), whole),
                    "averaged down from beyond largestPixels");
    }

    canvas.setInterpolation(Interpolation::none);

    nano::check(canvas.statistics().images == 0, "no image is counted");
    nano::check(canvas.getBitmap().pixels == before, "the canvas is unchanged");
    nano::check(!refused(image.view(), whole), "an image is drawn afterwards");
    auto upright = canvas.getBitmap().pixels;
    nano::check(upright != before);
    nano::check(!refused(image.view(), whole, turned), "and a turned one");
    nano::check(canvas.getBitmap().pixels != upright);
}

struct RandomImages
{
    explicit RandomImages(unsigned seed)
        : random(seed)
    {
    }

    Rect destinationOf(const TestImage& image, int width, int height)
    {
        auto x = random.get(-10, width);
        auto y = random.get(-10, height);

        constexpr double tiedScales[] = {0.25, 0.5, 1.5, 2.0};

        switch (random.get(0, 4))
        {
            case 0:
                return {(double) x,
                        (double) y,
                        (double) image.width,
                        (double) image.height};
            case 1:
                return {(double) x,
                        (double) y,
                        (double) random.get(1, 60),
                        (double) random.get(1, 60)};
            case 2:
                return {x + random.get(0, 255) / 256.0,
                        y + random.get(0, 255) / 256.0,
                        (double) image.width,
                        (double) image.height};
            case 3:
                return {(double) x,
                        (double) y,
                        image.width * tiedScales[random.get(0, 3)],
                        image.height * tiedScales[random.get(0, 3)]};
            default:
                return {random.get(-10.0, (double) width),
                        random.get(-10.0, (double) height),
                        random.get(0.1, 90.0),
                        random.get(0.1, 90.0)};
        }
    }

    // Upright half the time; around a point in or near the destination.
    Transform transformOf(const Rect& destination)
    {
        auto isWholePoint = random.get(0, 1) == 0;
        auto still = Point {destination.x + destination.width / 2.0,
                            destination.y + destination.height / 2.0};

        if (isWholePoint)
            still = {std::floor(still.x), std::floor(still.y)};

        auto amount = [&] { return random.get(-1.6, 1.6); };

        switch (random.get(0, 15))
        {
            case 0:
            case 1:
                return rotatedAround(still, random.get(-180.0, 180.0));
            case 2:
                return rotatedAround(still, 90.0 * random.get(1, 3));
            case 3:
                return around(still, 0.0, 1.0, -1.0, 0.0);
            case 4:
                return around(still, 1.0, 0.0, amount(), 1.0);
            case 5:
                return around(still, 1.0, amount(), 0.0, 1.0);
            case 6:
                return random.get(0, 1) == 0 ? around(still, -1.0, 0.0, 0.0, 1.0)
                                             : around(still, 1.0, 0.0, 0.0, -1.0);
            case 7:
            {
                auto a = amount();
                auto b = amount();
                auto c = amount();
                return around(still, a, b, c, amount());
            }
            default:
                return {};
        }
    }

    template <typename CanvasType>
    bool draw(CanvasType& canvas, int width, int height)
    {
        paintBackdrop(canvas);
        auto allDrawn = true;

        for (auto step = random.get(4, 14); step > 0; --step)
        {
            auto area = Rect {random.get(-5.0, width / 2.0),
                              random.get(-5.0, height / 2.0),
                              random.get(1.0, (double) width),
                              random.get(1.0, (double) height)};

            switch (random.get(0, 9))
            {
                case 0:
                    canvas.save();
                    break;
                case 1:
                    canvas.restore();
                    break;
                case 2:
                    canvas.clip(random.get(0, 1) == 0 ? ellipseIn(area)
                                                      : rectPath(area));
                    break;
                case 3:
                    canvas.beginLayer(area);
                    break;
                case 4:
                    canvas.endLayer();
                    break;
                default:
                    canvas.setBlendMode(
                        *blendModeNamed(random.get(0, blendModeCount - 1)));
                    canvas.setAlpha(random.get(0, 1) == 0 ? 1.0
                                                          : random.get(0.0, 1.0));
                    auto longestSide = random.get(0, 5) == 0 ? 300 : 70;
                    auto image = noiseImage(random.get(1, longestSide),
                                            random.get(1, longestSide),
                                            (std::uint32_t) random.get(1, 1 << 20),
                                            random.get(0, 2) == 0);
                    auto destination = destinationOf(image, width, height);
                    canvas.setInterpolation(everyQuality[random.get(0, 4)]);
                    auto transform = transformOf(destination);
                    allDrawn = canvas.drawImage(image.view(), destination, transform)
                               && allDrawn;
            }
        }

        return allDrawn;
    }

    Random random;
};

void checkRandomImages(const std::string& test,
                       Backend backend,
                       int count,
                       int firstScene = 0)
{
    if (!canRun(test, backend))
        return;

    auto comparison = Comparison {backend};
    auto tight = Comparison {backend, tightLimits()};

    for (auto scene = firstScene; scene < firstScene + count; ++scene)
    {
        auto sizes = Random {90210u + (unsigned) scene};
        auto width = sizes.get(1, 70);
        auto height = sizes.get(1, 70);
        auto draw = [&](auto& canvas)
        {
            auto images = RandomImages {5150u + (unsigned) scene};
            return images.draw(canvas, width, height);
        };
        auto& limited = scene % 8 == 7 ? tight : comparison;
        limited.check(Strings::format("scene {}", scene), width, height, draw);
    }

    comparison.report(test);
    tight.report(test + " at tight limits");
}

void checkBatch()
{
    auto image = noiseImage(9, 7, 61u, false);
    auto canvas = ComputeColorCanvas {64, 64, Backend::executor};
    auto drawn = 0;

    for (auto i = 0; i < 40; ++i)
    {
        auto isReduced = i % 2 == 1;
        canvas.setInterpolation(isReduced ? Interpolation::medium
                                          : Interpolation::none);
        auto size = isReduced ? Point {4.0, 3.0} : Point {9.0, 7.0};
        drawn += canvas.drawImage(image.view(), {i * 1.25, i * 1.1, size.x, size.y});
    }

    nano::check(drawn == 40);
    nano::check(canvas.statistics().images == 40);
    nano::check(canvas.statistics().submissions == 1,
                "forty images take one submission");
}

void checkState()
{
    auto image = noiseImage(9, 7, 71u, false);
    auto draw = [&](auto& canvas)
    {
        auto drawAt = [&](double x)
        { return canvas.drawImage(image.view(), {x, 2.0, 5.0, 4.0}); };
        canvas.setInterpolation(Interpolation::none);
        canvas.save();
        canvas.setInterpolation(Interpolation::medium);
        auto drawn = drawAt(1.0);
        canvas.restore();
        drawn = drawAt(7.0) && drawn;
        canvas.beginLayer();
        drawn = drawAt(13.0) && drawn;
        canvas.setInterpolation(Interpolation::high);
        drawn = drawAt(19.0) && drawn;
        canvas.endLayer();
        return drawAt(25.0) && drawn;
    };
    auto comparison = Comparison {Backend::executor};
    comparison.check("saved with the state and by layers", 32, 32, draw);
    comparison.report("Canvas/Compute/quick/imageInterpolationState");
}

auto tExecutorPlacement =
    nano::test("Canvas/Compute/quick/executorImagePlacement") = []
{
    checkPlacement("Canvas/Compute/quick/executorImagePlacement", Backend::executor);
};

auto tDevicePlacement = nano::test("Canvas/Compute/quick/deviceImagePlacement") = []
{ checkPlacement("Canvas/Compute/quick/deviceImagePlacement", Backend::device); };

auto tExecutorNeighbours =
    nano::test("Canvas/Compute/quick/executorImageNeighbours") = []
{
    checkNeighbours("Canvas/Compute/quick/executorImageNeighbours",
                    Backend::executor,
                    SceneSet::quick);
};

auto tDeviceNeighbours =
    nano::test("Canvas/Compute/quick/deviceImageNeighbours") = []
{
    checkNeighbours("Canvas/Compute/quick/deviceImageNeighbours",
                    Backend::device,
                    SceneSet::quick);
};

auto tFullExecutorNeighbours =
    nano::test("Canvas/Compute/executorImageNeighbours") = []
{
    checkNeighbours(
        "Canvas/Compute/executorImageNeighbours", Backend::executor, SceneSet::full);
};

auto tFullDeviceNeighbours = nano::test("Canvas/Compute/deviceImageNeighbours") = []
{
    checkNeighbours(
        "Canvas/Compute/deviceImageNeighbours", Backend::device, SceneSet::full);
};

auto tExecutorReductions =
    nano::test("Canvas/Compute/quick/executorImageReductions") = []
{
    checkReductions("Canvas/Compute/quick/executorImageReductions",
                    Backend::executor,
                    SceneSet::quick);
};

auto tDeviceReductions =
    nano::test("Canvas/Compute/quick/deviceImageReductions") = []
{
    checkReductions("Canvas/Compute/quick/deviceImageReductions",
                    Backend::device,
                    SceneSet::quick);
};

auto tFullExecutorReductions =
    nano::test("Canvas/Compute/executorImageReductions") = []
{
    checkReductions(
        "Canvas/Compute/executorImageReductions", Backend::executor, SceneSet::full);
};

auto tFullDeviceReductions = nano::test("Canvas/Compute/deviceImageReductions") = []
{
    checkReductions(
        "Canvas/Compute/deviceImageReductions", Backend::device, SceneSet::full);
};

auto tExecutorTransforms =
    nano::test("Canvas/Compute/quick/executorImageTransforms") = []
{
    checkTransforms("Canvas/Compute/quick/executorImageTransforms",
                    Backend::executor,
                    SceneSet::quick);
};

auto tDeviceTransforms =
    nano::test("Canvas/Compute/quick/deviceImageTransforms") = []
{
    checkTransforms("Canvas/Compute/quick/deviceImageTransforms",
                    Backend::device,
                    SceneSet::quick);
};

auto tFullExecutorTransforms =
    nano::test("Canvas/Compute/executorImageTransforms") = []
{
    checkTransforms(
        "Canvas/Compute/executorImageTransforms", Backend::executor, SceneSet::full);
};

auto tFullDeviceTransforms = nano::test("Canvas/Compute/deviceImageTransforms") = []
{
    checkTransforms(
        "Canvas/Compute/deviceImageTransforms", Backend::device, SceneSet::full);
};

auto tExecutorBlends = nano::test("Canvas/Compute/quick/executorImageBlends") = []
{ checkBlends("Canvas/Compute/quick/executorImageBlends", Backend::executor); };

auto tDeviceBlends = nano::test("Canvas/Compute/quick/deviceImageBlends") = []
{ checkBlends("Canvas/Compute/quick/deviceImageBlends", Backend::device); };

auto tExecutorClips = nano::test("Canvas/Compute/quick/executorImageClips") = []
{
    checkClipsAndLayers("Canvas/Compute/quick/executorImageClips",
                        Backend::executor,
                        SceneSet::quick);
};

auto tDeviceClips = nano::test("Canvas/Compute/quick/deviceImageClips") = []
{
    checkClipsAndLayers(
        "Canvas/Compute/quick/deviceImageClips", Backend::device, SceneSet::quick);
};

auto tFullExecutorClips = nano::test("Canvas/Compute/executorImageClips") = []
{
    checkClipsAndLayers(
        "Canvas/Compute/executorImageClips", Backend::executor, SceneSet::full);
};

auto tFullDeviceClips = nano::test("Canvas/Compute/deviceImageClips") = []
{
    checkClipsAndLayers(
        "Canvas/Compute/deviceImageClips", Backend::device, SceneSet::full);
};

auto tExecutorLarge = nano::test("Canvas/Compute/quick/executorLargeImage") = []
{
    checkBeyondOneDispatch("Canvas/Compute/quick/executorLargeImage",
                           Backend::executor);
};

auto tDeviceLarge = nano::test("Canvas/Compute/quick/deviceLargeImage") = []
{
    checkBeyondOneDispatch("Canvas/Compute/quick/deviceLargeImage", Backend::device);
};

auto tExecutorSparse =
    nano::test("Canvas/Compute/quick/executorImageSparseSamples") = []
{
    checkSparseSamples("Canvas/Compute/quick/executorImageSparseSamples",
                       Backend::executor);
};

auto tDeviceSparse = nano::test("Canvas/Compute/quick/deviceImageSparseSamples") = []
{
    checkSparseSamples("Canvas/Compute/quick/deviceImageSparseSamples",
                       Backend::device);
};

auto tExecutorBeyondLargest =
    nano::test("Canvas/Compute/quick/executorImageBeyondLargestPixels") = []
{
    checkBeyondLargestPixels("Canvas/Compute/quick/executorImageBeyondLargestPixels",
                             Backend::executor);
};

auto tDeviceBeyondLargest =
    nano::test("Canvas/Compute/quick/deviceImageBeyondLargestPixels") = []
{
    checkBeyondLargestPixels("Canvas/Compute/quick/deviceImageBeyondLargestPixels",
                             Backend::device);
};

auto tExecutorShadows = nano::test("Canvas/Compute/quick/executorImageShadows") = []
{ checkShadows("Canvas/Compute/quick/executorImageShadows", Backend::executor); };

auto tDeviceShadows = nano::test("Canvas/Compute/quick/deviceImageShadows") = []
{ checkShadows("Canvas/Compute/quick/deviceImageShadows", Backend::device); };

auto tExecutorShadowBlends =
    nano::test("Canvas/Compute/quick/executorImageShadowBlends") = []
{
    checkShadowBlends("Canvas/Compute/quick/executorImageShadowBlends",
                      Backend::executor);
};

auto tDeviceShadowBlends =
    nano::test("Canvas/Compute/quick/deviceImageShadowBlends") = []
{
    checkShadowBlends("Canvas/Compute/quick/deviceImageShadowBlends",
                      Backend::device);
};

auto tExecutorShadowExtremes =
    nano::test("Canvas/Compute/quick/executorImageShadowExtremes") = []
{
    checkShadowExtremes("Canvas/Compute/quick/executorImageShadowExtremes",
                        Backend::executor);
};

auto tDeviceShadowExtremes =
    nano::test("Canvas/Compute/quick/deviceImageShadowExtremes") = []
{
    checkShadowExtremes("Canvas/Compute/quick/deviceImageShadowExtremes",
                        Backend::device);
};

auto tExecutorShadowCrops =
    nano::test("Canvas/Compute/quick/executorImageShadowCrops") = []
{
    checkShadowCrops("Canvas/Compute/quick/executorImageShadowCrops",
                     Backend::executor);
};

auto tDeviceShadowCrops =
    nano::test("Canvas/Compute/quick/deviceImageShadowCrops") = []
{
    checkShadowCrops("Canvas/Compute/quick/deviceImageShadowCrops", Backend::device);
};

auto tShadowedImagesShareABatch =
    nano::test("Canvas/Compute/quick/shadowedImagesShareABatch") = []
{ checkShadowBatch(); };

auto tExecutorRefusals =
    nano::test("Canvas/Compute/quick/executorImageRefusals") = []
{ checkRefusals("Canvas/Compute/quick/executorImageRefusals", Backend::executor); };

auto tDeviceRefusals = nano::test("Canvas/Compute/quick/deviceImageRefusals") = []
{ checkRefusals("Canvas/Compute/quick/deviceImageRefusals", Backend::device); };

auto tImagesShareABatch =
    nano::test("Canvas/Compute/quick/imagesShareABatch") = [] { checkBatch(); };

auto tInterpolationState =
    nano::test("Canvas/Compute/quick/imageInterpolationState") = []
{ checkState(); };

auto tQuickExecutorRandom =
    nano::test("Canvas/Compute/quick/executorRandomImages") = []
{
    checkRandomImages(
        "Canvas/Compute/quick/executorRandomImages", Backend::executor, 40);
};

auto tQuickDeviceRandom = nano::test("Canvas/Compute/quick/deviceRandomImages") = []
{
    checkRandomImages(
        "Canvas/Compute/quick/deviceRandomImages", Backend::device, 120);
};

auto tExecutorRandom = nano::test("Canvas/Compute/executorRandomImages") = []
{
    checkRandomImages("Canvas/Compute/executorRandomImages", Backend::executor, 600);
};

void checkDeviceRandomPart(int part)
{
    constexpr auto scenesInPart = 750;
    checkRandomImages(
        Strings::format("Canvas/Compute/deviceRandomImagesPart{}", part),
        Backend::device,
        scenesInPart,
        (part - 1) * scenesInPart);
}

auto tDeviceRandomPart1 = nano::test("Canvas/Compute/deviceRandomImagesPart1") = []
{ checkDeviceRandomPart(1); };

auto tDeviceRandomPart2 = nano::test("Canvas/Compute/deviceRandomImagesPart2") = []
{ checkDeviceRandomPart(2); };

auto tDeviceRandomPart3 = nano::test("Canvas/Compute/deviceRandomImagesPart3") = []
{ checkDeviceRandomPart(3); };

auto tDeviceRandomPart4 = nano::test("Canvas/Compute/deviceRandomImagesPart4") = []
{ checkDeviceRandomPart(4); };
} // namespace ComputeImageTests
