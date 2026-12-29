#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/TestSupport/GPUReadback.h>

#include <memory>

using namespace CanvasTesting;

namespace CanvasComputeWaitTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;

constexpr auto side = 512;
constexpr auto unitSquare = Rect {0, 0, side, side};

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

// A rectangle, an ellipse in a blend mode, a thin line and a gradient, each placed
// and coloured by `step`.
template <typename CanvasType>
void drawStep(CanvasType& canvas, int step)
{
    auto at = 11.0 * step;
    auto tint = 0.07 * step;

    canvas.setBlendMode(BlendMode::normal);
    canvas.setFillColor(0.95 - tint, tint, 0.3);
    canvas.fillRect({at + 0.5, 20.25 + at, 260, 180});

    canvas.setBlendMode(step % 2 == 0 ? BlendMode::luminosity : BlendMode::overlay);
    canvas.setFillColor(tint, 0.4, 0.95 - tint, 0.8);
    canvas.fill(ellipseIn({at, 2 * at, 480.0 - 2 * at, 300.0 + at}));

    auto line = Path {};
    line.moveTo({3.0 + at, 5.0});
    line.lineTo({500.0, 490.0 - 3 * at});
    canvas.setBlendMode(BlendMode::normal);
    canvas.setStrokeColor(tint, 0.9 - tint, 0.2);
    canvas.stroke(line, {.width = 0.75});

    auto stops = Vector<GradientStop> {{0.0, 1.0 - tint, 0.2, tint, 0.6},
                                       {1.0, tint, 0.8, 0.5, 0.2}};
    canvas.save();
    canvas.clip(ellipseIn({200.0 - at, 100.0 + at, 200, 220}));
    canvas.drawLinearGradient(stops, {at, 0}, {400, 300 + at}, {true, true});
    canvas.restore();
}

// Work that keeps the GPU behind the CPU while the first steps are drawn.
template <typename CanvasType>
void drawBacklog(CanvasType& canvas)
{
    canvas.setBlendMode(BlendMode::luminosity);

    for (auto i = 0; i < 25; ++i)
    {
        canvas.setFillColor(0.03 * i, 0.5, 1.0 - 0.03 * i, 0.5);
        canvas.fillRect(unitSquare);
    }
}

GPU::Texture makeTarget()
{
    auto descriptor = GPU::TextureDescriptor {};
    descriptor.width = side;
    descriptor.height = side;
    descriptor.renderTarget = true;
    return GPU::Device::shared().makeTexture(descriptor);
}

Vector<std::uint8_t> bytesIn(const GPU::Texture& texture)
{
    auto bytes = Vector<std::uint8_t> {};
    bytes.resize(4 * side * side);
    texture.read(bytes.data());
    return bytes;
}

void showIn(const GPU::Texture& texture,
            GPU::Frame& frame,
            const ComputeColorCanvas& canvas)
{
    auto redirect = GPU::Frame::Redirect {frame, texture, 1.f};
    canvas.drawInto(frame);
}

constexpr auto nestedClips = 5;
constexpr auto nestedSteps = nestedClips + 2;

template <typename CanvasType>
void fillNested(CanvasType& canvas, int step)
{
    auto tint = 0.12 * step;
    canvas.setBlendMode(BlendMode::normal);
    canvas.setFillColor(1.0 - tint, tint, 0.5, 0.7);
    canvas.fillRect(unitSquare);
}

// A saved clip more each step, then two restored in each of the last steps, with a
// fill through every clip.
template <typename CanvasType>
void drawNestedStep(CanvasType& canvas, int step)
{
    if (step < nestedClips)
    {
        auto inset = 23.5 * step;
        canvas.save();
        canvas.clip(
            ellipseIn({inset, 0.5 * inset, side - 1.5 * inset, side - 2 * inset}));
        fillNested(canvas, step);
        return;
    }

    for (auto i = 0; i < 2; ++i)
    {
        canvas.restore();
        fillNested(canvas, 2 * (nestedSteps - step) - i);
    }
}

// Draws every step on one canvas and shows each in a texture of its own, all in one
// frame, which waits for the GPU only as it ends; then compares the textures.
template <typename DrawStep>
void checkSteps(ComputeColorCanvas& canvas, int steps, const DrawStep& drawNext)
{
    auto reference = ColorCanvas {side, side};
    auto expected = Vector<Vector<std::uint8_t>> {};
    auto shown = OwnedVector<GPU::Texture> {};
    drawBacklog(reference);

    for (auto step = 0; step < steps; ++step)
    {
        drawNext(reference, step);
        expected.add(bytesOf(reference.getBitmap()));
        shown.createNew(makeTarget());
    }

    auto showSteps = [&](GPU::Frame& frame)
    {
        {
            auto pause = GPU::Frame::Pause {frame};
            drawBacklog(canvas);
        }

        for (auto step = 0; step < steps; ++step)
        {
            {
                auto pause = GPU::Frame::Pause {frame};
                drawNext(canvas, step);
            }

            showIn(*shown[step], frame, canvas);
        }
    };
    Testing::runBareFrame(showSteps);

    for (auto step = 0; step < steps; ++step)
        nano::check(bytesIn(*shown[step]) == expected[step],
                    "step " + std::to_string(step) + " as ColorCanvas draws it");

    nano::check(bytesOf(canvas.getBitmap()) == expected.back());
}

void checkSteps(ComputeColorCanvas& canvas, int steps)
{
    auto draw = [](auto& canvasToUse, int step) { drawStep(canvasToUse, step); };
    checkSteps(canvas, steps, draw);
}

void checkNestedSteps(ComputeColorCanvas& canvas)
{
    auto draw = [](auto& canvasToUse, int step)
    { drawNestedStep(canvasToUse, step); };
    checkSteps(canvas, nestedSteps, draw);
}

auto tNoWaits = nano::test("Canvas/Compute/quick/deviceRedrawsWithoutWaiting") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceRedrawsWithoutWaiting"))
        return;

    auto canvas = ComputeColorCanvas {side, side, Backend::device};
    checkSteps(canvas, 6);
    const auto& stats = canvas.statistics();
    nano::check(stats.submissions >= 6 && stats.blockingWaits == 0);
    nano::check(stats.uncheckedSubmissions == 0, "every row's fuel is checked");
    nano::check(stats.largestThreadUsed > 0);
};

// More redraws than submissions in flight, so that memory is used again.
auto tManyInFlight = nano::test("Canvas/Compute/quick/deviceRedrawsInFlight") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceRedrawsInFlight"))
        return;

    auto canvas = ComputeColorCanvas {side, side, Backend::device};
    checkSteps(canvas, 12);
};

auto tResumed = nano::test("Canvas/Compute/quick/deviceRedrawsResumed") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceRedrawsResumed"))
        return;

    constexpr auto pausing =
        CoverageLimits {.threadFuel = 700, .submissionFuel = 400000};
    auto canvas = ComputeColorCanvas {side, side, Backend::device, pausing};
    checkSteps(canvas, 3);
    nano::check(canvas.statistics().blockingWaits > 0,
                "a resumed row is waited for");
};

auto tFirstClips = nano::test("Canvas/Compute/quick/deviceFirstClips") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceFirstClips"))
        return;

    auto reference = ColorCanvas {side, side};
    auto canvas = ComputeColorCanvas {side, side, Backend::device};

    for (auto step = 0; step < nestedSteps; ++step)
    {
        drawNestedStep(reference, step);
        drawNestedStep(canvas, step);
    }

    nano::check(canvas.statistics().clipSlots > 1, "the clip buffer grows");
    nano::check(canvas.statistics().blockingWaits == 0);
    nano::check(bytesOf(canvas.getBitmap()) == bytesOf(reference.getBitmap()));
};

auto tSavedClips = nano::test("Canvas/Compute/quick/deviceGrowsUnderSavedClips") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceGrowsUnderSavedClips"))
        return;

    auto canvas = ComputeColorCanvas {side, side, Backend::device};
    checkNestedSteps(canvas);
    nano::check(canvas.statistics().clipSlots == 8, "the clip buffer grows thrice");
    nano::check(canvas.statistics().blockingWaits == 0);
};

auto tSpilledClips = nano::test("Canvas/Compute/quick/deviceGrowsThenSpills") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceGrowsThenSpills"))
        return;

    constexpr auto twoSlots = CoverageLimits {.clipSlotWords = 2 * side * side};
    auto canvas = ComputeColorCanvas {side, side, Backend::device, twoSlots};
    checkNestedSteps(canvas);
    nano::check(canvas.statistics().clipSlots == 2);
    nano::check(canvas.statistics().clipSpills > 0);
};

auto tDestroyed = nano::test("Canvas/Compute/quick/deviceDestroyedInFlight") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceDestroyedInFlight"))
        return;

    constexpr auto canvases = 4;
    auto expected = Vector<Vector<std::uint8_t>> {};
    auto shown = OwnedVector<GPU::Texture> {};

    for (auto step = 0; step < canvases; ++step)
    {
        auto reference = ColorCanvas {side, side};
        drawBacklog(reference);
        drawStep(reference, step);
        expected.add(bytesOf(reference.getBitmap()));
        shown.createNew(makeTarget());
    }

    auto showAndDestroy = [&](GPU::Frame& frame)
    {
        for (auto step = 0; step < canvases; ++step)
        {
            auto pause = std::make_unique<GPU::Frame::Pause>(frame);
            auto canvas = ComputeColorCanvas {side, side, Backend::device};
            drawBacklog(canvas);
            drawStep(canvas, step);
            pause.reset();
            showIn(*shown[step], frame, canvas);
        }
    };
    Testing::runBareFrame(showAndDestroy);

    for (auto step = 0; step < canvases; ++step)
        nano::check(bytesIn(*shown[step]) == expected[step],
                    "canvas " + std::to_string(step));
};
} // namespace CanvasComputeWaitTests
