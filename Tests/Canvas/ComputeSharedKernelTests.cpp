#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/GPU/Shader/ShaderLibraryCache.h>
#include <eacp/TestSupport/GPUReadback.h>

using namespace CanvasTesting;

namespace CanvasSharedKernelTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeColorCanvas;

constexpr auto scenes = 4;
constexpr auto stepsPerScene = 3;

int widthOf(int scene)
{
    return 90 + 37 * scene;
}

int heightOf(int scene)
{
    return 150 - 23 * scene;
}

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

void drawShapes(ComputeColorCanvas& canvas, double at, double tint, BlendMode mode)
{
    canvas.setBlendMode(BlendMode::normal);
    canvas.setFillColor(0.9 - tint, tint, 0.3);
    canvas.fillRect({at + 0.5, 7.25, 60, 40});
    canvas.setBlendMode(mode);
    canvas.setFillColor(tint, 0.6, 0.8 - tint, 0.7);
    canvas.fill(ellipseIn({3 + at, 5, 70, 60 + at}));

    auto line = Path {};
    line.moveTo({2.0, 3.0 + at});
    line.lineTo({80.0 + at, 61.0});
    canvas.setBlendMode(BlendMode::normal);
    canvas.setStrokeColor(tint, 0.9 - tint, 0.2);
    canvas.stroke(line, {.width = 0.75});
}

void drawGradients(ComputeColorCanvas& canvas,
                   double at,
                   double tint,
                   BlendMode mode)
{
    auto stops = Vector<GradientStop> {{0.0, 1.0 - tint, 0.2, tint, 0.6},
                                       {1.0, tint, 0.8, 0.5, 0.9}};
    canvas.save();
    canvas.clip(ellipseIn({10 - at, 4 + at, 80, 60}));
    nano::check(canvas.drawLinearGradient(stops, {at, 0}, {70, 50}, {true, true}));
    canvas.setBlendMode(mode);
    nano::check(canvas.drawRadialGradient(
        stops, {40, 30 + at}, 2, {40, 30 + at}, 30, {true, false}));
    canvas.restore();
}

void drawImages(ComputeColorCanvas& canvas, double at, double tint, BlendMode mode)
{
    constexpr auto side = 48;
    auto pixels = Vector<std::uint8_t> {};

    for (auto row = 0; row < side; ++row)
        for (auto column = 0; column < side; ++column)
            for (auto channel: {5 * column, 5 * row, (int) (200 * tint), 255})
                pixels.add((std::uint8_t) channel);

    auto image = ImageView {pixels.data(), side, side, 4 * side};
    auto turned = Transform {0.9, 0.3, -0.3, 0.9, 12, at};
    canvas.setInterpolation(Interpolation::high);
    nano::check(canvas.drawImage(image, {at, 3, 17, 13}));
    canvas.setInterpolation(Interpolation::standard);
    nano::check(canvas.drawImage(image, {30, 5 + at, 50, 41}, turned));
    canvas.setBlendMode(mode);
    nano::check(canvas.drawImage(image, {20 + at, 11, 44, 37}));
    nano::check(canvas.drawImage(image, {25, 9 + at, 50, 41}, turned));
    canvas.setBlendMode(BlendMode::normal);
}

void drawLayers(ComputeColorCanvas& canvas, double at, double tint, BlendMode mode)
{
    canvas.save();
    canvas.setShadow({3, -4}, 5 + at, tint, 0.1, 0.4, 0.8);
    canvas.beginLayer();
    canvas.setFillColor(0.2, 0.9 - tint, tint, 0.8);
    canvas.fill(ellipseIn({12 + at, 10, 50, 40}));
    canvas.endLayer();
    canvas.clearShadow();
    canvas.setBlendMode(mode);
    canvas.beginLayer();
    canvas.setFillColor(0.8, tint, 0.1, 0.6);
    canvas.fillRect({20.5, 15 + at, 40, 30});
    canvas.endLayer();
    canvas.restore();
}

// Every scene draws with every kernel, in an order and with values of its own.
void drawStep(ComputeColorCanvas& canvas, int scene, int step)
{
    using Draw = void (*)(ComputeColorCanvas&, double, double, BlendMode);
    constexpr Draw draws[] = {drawShapes, drawGradients, drawImages, drawLayers};
    auto at = 3.0 * scene + 5.0 * step;
    auto tint = 0.15 * scene + 0.1 * step;
    auto mode = scene % 2 == 0 ? BlendMode::luminosity : BlendMode::overlay;

    for (auto i = 0; i < 4; ++i)
        draws[(scene + step + i) % 4](canvas, at, tint, mode);
}

void drawScene(ComputeColorCanvas& canvas, int scene)
{
    for (auto step = 0; step < stepsPerScene; ++step)
    {
        drawStep(canvas, scene, step);
        canvas.flush();
    }
}

Vector<std::uint8_t> drawnAlone(int scene)
{
    auto canvas =
        ComputeColorCanvas {widthOf(scene), heightOf(scene), Backend::device};
    drawScene(canvas, scene);
    return bytesOf(canvas.getBitmap());
}

Vector<Vector<std::uint8_t>> allDrawnAlone()
{
    auto drawn = Vector<Vector<std::uint8_t>> {};

    for (auto scene = 0; scene < scenes; ++scene)
        drawn.add(drawnAlone(scene));

    return drawn;
}

auto tInterleaved = nano::test("Canvas/Compute/quick/deviceCanvasesInterleaved") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceCanvasesInterleaved"))
        return;

    auto expected = allDrawnAlone();
    auto canvases = OwnedVector<ComputeColorCanvas> {};

    for (auto scene = 0; scene < scenes; ++scene)
        canvases.createNew(widthOf(scene), heightOf(scene), Backend::device);

    auto descriptor = GPU::TextureDescriptor {};
    descriptor.width = widthOf(scenes);
    descriptor.height = heightOf(0);
    descriptor.renderTarget = true;
    auto shown = GPU::Device::shared().makeTexture(descriptor);

    auto drawInTurn = [&](GPU::Frame& frame)
    {
        for (auto step = 0; step < stepsPerScene; ++step)
            for (auto scene = 0; scene < scenes; ++scene)
            {
                {
                    auto pause = GPU::Frame::Pause {frame};
                    drawStep(*canvases[scene], scene, step);
                }

                auto redirect = GPU::Frame::Redirect {frame, shown, 1.f};
                canvases[scene]->drawInto(frame);
            }
    };
    Testing::runBareFrame(drawInTurn);

    for (auto scene = 0; scene < scenes; ++scene)
        nano::check(bytesOf(canvases[scene]->getBitmap()) == expected[scene],
                    "scene " + std::to_string(scene));
};

auto tAfterDestroyed =
    nano::test("Canvas/Compute/quick/deviceCanvasAfterAnotherDestroyed") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceCanvasAfterAnotherDestroyed"))
        return;

    auto expected = allDrawnAlone();
    auto kept = ComputeColorCanvas {widthOf(0), heightOf(0), Backend::device};
    drawStep(kept, 0, 0);
    kept.flush();

    {
        auto destroyed =
            ComputeColorCanvas {widthOf(1), heightOf(1), Backend::device};
        drawScene(destroyed, 1);
        nano::check(bytesOf(destroyed.getBitmap()) == expected[1]);
    }

    auto created = ComputeColorCanvas {widthOf(2), heightOf(2), Backend::device};
    drawScene(created, 2);

    for (auto step = 1; step < stepsPerScene; ++step)
        drawStep(kept, 0, step);

    nano::check(bytesOf(created.getBitmap()) == expected[2]);
    nano::check(bytesOf(kept.getBitmap()) == expected[0]);
};

// Preparing a kernel acquires its library from the device's cache.
int kernelsPrepared()
{
    auto& device = GPU::Device::shared();
    auto stats = GPU::ShaderLibraryCache::of(device).stats();
    return stats.compiles + stats.hits;
}

auto tPreparedOnce = nano::test("Canvas/Compute/quick/deviceKernelsShared") = []
{
    if (!canDraw("Canvas/Compute/quick/deviceKernelsShared"))
        return;

    auto atStart = kernelsPrepared();
    auto forOneSet = 0;

    {
        auto first = ComputeColorCanvas {widthOf(0), heightOf(0), Backend::device};
        drawScene(first, 0);
        forOneSet = kernelsPrepared() - atStart;
        nano::check(forOneSet > 0);

        auto second = ComputeColorCanvas {widthOf(1), heightOf(1), Backend::device};
        drawScene(second, 1);
        nano::check(kernelsPrepared() == atStart + forOneSet,
                    "a second canvas prepares no kernel");
    }

    auto third = ComputeColorCanvas {widthOf(2), heightOf(2), Backend::device};
    drawScene(third, 2);
    nano::check(kernelsPrepared() == atStart + 2 * forOneSet,
                "the kernels go with the last canvas");
};
} // namespace CanvasSharedKernelTests
