#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/Canvas/Shadow.h>
#include <eacp/CanvasGPU/ShadowKernels.h>
#include <eacp/Core/Utils/Random.h>

using namespace CanvasTesting;

namespace ComputeShadowTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;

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

Mask randomCoverage(Random& random, int width, int height)
{
    auto mask = Mask {width, height};
    auto isSparse = random.get(0, 1) == 0;

    for (auto& pixel: mask.pixels)
        if (!isSparse || random.get(0, 19) == 0)
            pixel = random.get(0, 2) == 0 ? 255 : random.get(0, 255);

    return mask;
}

PixelBox randomBox(Random& random, int reach)
{
    auto left = random.get(-reach, reach);
    auto top = random.get(-reach, reach);
    return {left, top, left + random.get(1, 90), top + random.get(1, 90)};
}

void checkKernels(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto random = Random {20270103u};
    auto lit = 0;

    for (auto radius: {0, 1, 2, 20, 60, 199})
    {
        auto weights = shadowWeights(radius);
        auto identical = 0;
        constexpr auto cases = 12;

        for (auto i = 0; i < cases; ++i)
        {
            auto casterBox = randomBox(random, 60);
            auto caster = randomCoverage(random,
                                         casterBox.right - casterBox.left,
                                         casterBox.bottom - casterBox.top);
            auto shift = ShadowShift {random.get(-40, 40), random.get(-40, 40)};
            auto frame = PixelBox {-20, -30, 100, 90};
            auto landing = intersectBoxes(randomBox(random, 30), frame);
            auto expected =
                castShadow(caster, casterBox, shift, weights, landing, frame);
            auto got = CanvasGPU::runShadow(
                backend, caster, casterBox, shift, weights, landing, frame);
            identical += got.pixels == expected.pixels ? 1 : 0;

            for (auto value: expected.pixels)
                lit += value != 0 ? 1 : 0;
        }

        Console::print(Strings::format("[exact] {} radius {}: {} of {} identical",
                                       test,
                                       radius,
                                       identical,
                                       cases));
        nano::check(identical == cases, "every shadow is castShadow's");
    }

    nano::check(lit > 0, "the shadows are not empty");
}

auto tExecutorKernels = nano::test("Canvas/Compute/quick/executorShadowKernels") = []
{ checkKernels("Canvas/Compute/quick/executorShadowKernels", Backend::executor); };

auto tDeviceKernels = nano::test("Canvas/Compute/quick/deviceShadowKernels") = []
{ checkKernels("Canvas/Compute/quick/deviceShadowKernels", Backend::device); };

template <typename CanvasType>
void drawCards(CanvasType& canvas)
{
    for (auto i = 0; i < 6; ++i)
    {
        auto x = 8.0 + 30.0 * i;
        auto card = Path {};
        card.addEllipse({x, 20.0, 26.0, 40.0});
        canvas.setShadow({2.0, -3.0}, 6.0, 0.0, 0.1, 0.2, 0.6);
        canvas.setFillColor(0.9, 0.4, 0.1);
        canvas.fill(card);
        canvas.beginLayer();
        canvas.fillRect({x, 70.0, 20.0, 15.5});
        canvas.endLayer();
    }
}

auto tBatch = nano::test("Canvas/Compute/quick/shadowsShareABatch") = []
{
    auto expected = ColorCanvas {200, 100};
    drawCards(expected);
    auto canvas = ComputeColorCanvas {200, 100, Backend::executor};
    drawCards(canvas);
    auto oneShape = ComputeColorCanvas {200, 100, Backend::executor};
    auto ellipse = Path {};
    ellipse.addEllipse({8.0, 20.0, 26.0, 40.0});
    oneShape.fill(ellipse);
    nano::check(canvas.statistics().shadows == 12);
    nano::check(canvas.statistics().submissions == oneShape.statistics().submissions,
                "twelve shadows take the submissions of one fill");
    nano::check(canvas.getBitmap().pixels == expected.getBitmap().pixels);
};

template <typename CanvasType>
void drawWideBlur(CanvasType& canvas)
{
    canvas.setShadow({30.0, -40.0}, 199.0, 0.2, 0.0, 0.4, 1.0);
    canvas.setFillColor(0.2, 0.7, 0.3);
    auto shape = Path {};
    shape.addEllipse({40.0, 30.0, 300.0, 200.0});
    canvas.fill(shape);
}

void checkSplitBlur(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto expected = ColorCanvas {400, 300};
    drawWideBlur(expected);
    auto limits = CoverageLimits {};
    limits.submissionFuel = 1 << 21;
    auto canvas = ComputeColorCanvas {400, 300, backend, limits};
    drawWideBlur(canvas);
    nano::check(canvas.statistics().submissions > 4, "the blur is split");
    nano::check(canvas.statistics().largestSubmissionBound <= limits.submissionFuel);
    nano::check(canvas.getBitmap().pixels == expected.getBitmap().pixels);
}

auto tExecutorSplit = nano::test("Canvas/Compute/quick/executorSplitBlur") = []
{ checkSplitBlur("Canvas/Compute/quick/executorSplitBlur", Backend::executor); };

auto tDeviceSplit = nano::test("Canvas/Compute/quick/deviceSplitBlur") = []
{ checkSplitBlur("Canvas/Compute/quick/deviceSplitBlur", Backend::device); };

// Offsets for which the shape's box would exceed 2^26 pixels.
template <typename CanvasType>
void drawDistantShadows(CanvasType& canvas)
{
    auto clip = Path {};
    clip.addEllipse({4.3, 2.7, 52.0, 41.0});
    canvas.clip(clip);
    canvas.setShadow({9000.0, -9000.0}, 5.0, 0.7, 0.1, 0.2, 0.9);
    canvas.setFillColor(0.1, 0.6, 0.9);

    auto shape = Path {};
    shape.addEllipse({-8990.0, 9010.0, 30.0, 20.0});
    shape.addEllipse({20.5, 5.5, 20.0, 18.0});
    canvas.fill(shape);
    canvas.fillRect({30.25, 25.5, 9.0, 9.0});

    auto style = StrokeStyle {};
    style.width = 0.75;
    canvas.stroke(shape, style, {});

    canvas.beginLayer();
    canvas.fillRect({10.0, 30.0, 14.0, 9.0});
    canvas.endLayer();
}

void checkDistantShadows(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto expected = ColorCanvas {64, 48};
    drawDistantShadows(expected);
    auto canvas = ComputeColorCanvas {64, 48, backend};
    drawDistantShadows(canvas);
    nano::check(canvas.getBitmap().pixels == expected.getBitmap().pixels);
}

auto tExecutorDistant =
    nano::test("Canvas/Compute/quick/executorDistantShadows") = []
{
    checkDistantShadows("Canvas/Compute/quick/executorDistantShadows",
                        Backend::executor);
};

auto tDeviceDistant = nano::test("Canvas/Compute/quick/deviceDistantShadows") = []
{
    checkDistantShadows("Canvas/Compute/quick/deviceDistantShadows",
                        Backend::device);
};

// Dither tiles that start outside the bitmap, with columns plain, as in constant
// rows and halved, straight on the canvas and in a layer.
template <typename CanvasType>
void drawShadowedGradients(CanvasType& canvas)
{
    auto stops = Vector<GradientStop> {};
    stops.add({0.0, 1.0, 0.3, 0.0, 0.8});
    stops.add({1.0, 0.0, 0.1, 1.0, 0.25});
    auto everywhere = GradientExtent {true, true};

    auto drawAll = [&](Point offset, double blur)
    {
        canvas.setShadow(offset, blur, 0.1, 0.5, 0.2, 0.7);
        canvas.save();
        auto left = Path {};
        left.addEllipse({3.4, 6.2, 60.0, 70.0});
        canvas.clip(left);
        canvas.drawLinearGradient(stops, {5.0, 10.0}, {80.0, 60.0}, everywhere);
        canvas.drawLinearGradient(stops, {5.0, 10.0}, {5.0, 60.0}, everywhere);
        canvas.restore();
        canvas.save();
        auto right = Path {};
        right.addRect({70.0, 9.0, 41.0, 50.0});
        canvas.clip(right);
        canvas.drawRadialGradient(stops, {90.0, 40.0}, 0.0, {90.0, 40.0}, 30.0, {});
        canvas.drawRadialGradient(
            stops, {90.0, 40.0}, 5.0, {95.0, 35.0}, 25.0, everywhere);
        canvas.restore();
    };

    for (auto offset: {Point {3.0, -5.0}, Point {-13.0, 6.0}, Point {900.0, 0.0}})
        for (auto blur: {0.0, 7.0, 30.0})
        {
            drawAll(offset, blur);
            canvas.setAlpha(0.6);
            canvas.beginLayer({10.0, 4.0, 95.0, 70.0});
            drawAll(offset, blur);
            canvas.endLayer();
            canvas.setAlpha(1.0);
        }
}

void checkShadowedGradients(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto expected = ColorCanvas {120, 90};
    drawShadowedGradients(expected);

    for (auto fuel: {std::int64_t {1} << 23, std::int64_t {1} << 17})
    {
        auto limits = CoverageLimits {.submissionFuel = fuel};
        auto canvas = ComputeColorCanvas {120, 90, backend, limits};
        drawShadowedGradients(canvas);
        nano::check(canvas.statistics().gradients == 72);
        nano::check(canvas.statistics().shadows == 81);
        nano::check(canvas.statistics().largestSubmissionBound
                    <= limits.submissionFuel);
        nano::check(canvas.getBitmap().pixels == expected.getBitmap().pixels);
    }
}

auto tExecutorGradients =
    nano::test("Canvas/Compute/quick/executorShadowedGradients") = []
{
    checkShadowedGradients("Canvas/Compute/quick/executorShadowedGradients",
                           Backend::executor);
};

auto tDeviceGradients =
    nano::test("Canvas/Compute/quick/deviceShadowedGradients") = []
{
    checkShadowedGradients("Canvas/Compute/quick/deviceShadowedGradients",
                           Backend::device);
};

auto tRefusal = nano::test("Canvas/Compute/quick/shadowedGradientRefusals") = []
{
    auto canvas = ComputeColorCanvas {40, 30, Backend::executor};
    auto stops = Vector<GradientStop> {};
    stops.add({0.0, 1.0, 0.0, 0.0, 1.0});
    stops.add({1.0, 0.0, 0.0, 1.0, 1.0});
    canvas.setShadow({2.0, 2.0}, 3.0, 0.0, 0.0, 0.0, 0.5);
    auto blank = ColorCanvas {40, 30};

    nano::check(!canvas.drawRadialGradient(
                    stops, {0.0, 0.0}, 0.0, {0.0, 0.0}, 0.001, {true, true}),
                "a radial gradient whose values leave 2^22 cells is refused");
    nano::check(canvas.getBitmap().pixels == blank.getBitmap().pixels,
                "a refused gradient casts no shadow");

    nano::check(
        canvas.drawLinearGradient(stops, {0.0, 0.0}, {1.0e8, 0.0}, {true, true}),
        "a linear gradient over 2^22 cells is not refused");
    nano::check(canvas.getBitmap().pixels == blank.getBitmap().pixels,
                "a gradient that draws nothing casts no shadow");
};

auto tFar = nano::test("Canvas/Compute/quick/farShadowThrows") = []
{
    auto canvas = ComputeColorCanvas {4, 4, Backend::executor};
    canvas.setShadow({600000.0, 0.0}, 0.0, 0.0, 0.0, 0.0, 1.0);
    auto threw = false;

    try
    {
        canvas.fillRect({0.0, 0.0, 2.0, 2.0});
    }
    catch (const std::length_error&)
    {
        threw = true;
    }

    nano::check(threw);
};
} // namespace ComputeShadowTests
