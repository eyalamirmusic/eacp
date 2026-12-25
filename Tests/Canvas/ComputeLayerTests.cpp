#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/Core/Utils/Random.h>

#include <array>

using namespace CanvasTesting;

namespace ComputeLayerTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;

constexpr auto deepest = 5;

// One seeded scene: the same calls on any canvas for the same seed.
template <typename CanvasType>
struct LayerScene
{
    LayerScene(CanvasType& canvasToUse,
               unsigned seed,
               int widthToUse,
               int heightToUse,
               bool withShadowsToUse)
        : canvas(canvasToUse)
        , random(seed)
        , width(widthToUse)
        , height(heightToUse)
        , withShadows(withShadowsToUse)
    {
    }

    double unit()
    {
        return random.get(0, 3) == 0 ? 1.0 : (double) random.get(0.0, 1.0);
    }

    double x() { return random.get(-0.3, 1.3) * width; }
    double y() { return random.get(-0.3, 1.3) * height; }

    Point point()
    {
        auto across = x();
        auto up = y();
        return {across, up};
    }

    Rect rect()
    {
        auto corner = point();
        auto right = random.get(-0.2, 1.0) * width;
        auto up = random.get(-0.2, 1.0) * height;
        auto onGrid = random.get(0, 1) == 0;
        auto snap = [&](double v) { return onGrid ? std::round(v) : v; };
        return {snap(corner.x), snap(corner.y), snap(right), snap(up)};
    }

    BlendMode mode() { return *blendModeNamed(random.get(0, 27)); }

    Path shape()
    {
        auto path = Path {};
        auto kind = random.get(0, 3);

        if (kind == 0)
            path.addRect(rect());
        else if (kind == 1)
            path.addEllipse(rect());
        else
        {
            path.moveTo(point());

            for (auto vertex = random.get(2, 6); vertex > 0; --vertex)
                if (random.get(0, 3) == 0)
                {
                    auto control = point();
                    path.quadTo(control, point());
                }
                else
                    path.lineTo(point());

            path.close();
        }

        return path;
    }

    FillRule rule()
    {
        return random.get(0, 2) == 0 ? FillRule::evenOdd : FillRule::nonZero;
    }

    void setColour()
    {
        auto red = unit();
        auto green = unit();
        auto blue = unit();
        auto alpha = unit();

        if (random.get(0, 1) == 0)
            canvas.setFillColor(red, green, blue, alpha);
        else
            canvas.setStrokeColor(red, green, blue, alpha);
    }

    void drawGradient()
    {
        auto stops = Vector<GradientStop> {};

        for (auto location: {0.0, 0.4, 1.0})
        {
            auto red = unit();
            auto green = unit();
            auto blue = unit();
            stops.add({location, red, green, blue, unit()});
        }

        auto isExtendedBack = random.get(0, 1) == 0;
        auto extent = GradientExtent {isExtendedBack, random.get(0, 1) == 0};
        auto start = point();
        auto end = point();
        auto radius = random.get(0.3, 0.9) * width;
        auto isLinear = random.get(0, 1) == 0;
        auto shape = random.get(0, 2);

        if (isLinear && shape == 0)
            end.x = start.x;

        auto startRadius = shape == 0 ? 0.0 : 0.1 * radius;
        auto endCentre = start;

        if (shape == 2)
            endCentre = {start.x + 0.3 * radius, start.y - 0.2 * radius};

        if (canvas.hasShadow())
            ++shadowedGradients;

        auto draw = [&]
        {
            if (isLinear)
                return canvas.drawLinearGradient(stops, start, end, extent, {});

            return canvas.drawRadialGradient(
                stops, start, startRadius, endCentre, radius, extent, {});
        };
        isDrawn = wasDrawn(draw) && isDrawn;
    }

    void drawStroke()
    {
        auto style = StrokeStyle {};
        style.width =
            random.get(0, 2) == 0 ? random.get(1.0, 6.0) : random.get(0.2, 1.0);
        canvas.stroke(shape(), style, {});
    }

    void drawGlyph()
    {
        auto outline = Path {};
        outline.addEllipse({100.0, 0.0, 1100.0, 1100.0});
        outline.addRect({300.0, 200.0, 500.0, 900.0});
        auto style = GlyphStyle {};
        style.size = random.get(8.0, 30.0);
        style.smoothing = random.get(0, 1) == 0;
        canvas.fillGlyph(outline, style, point());
    }

    void beginLayer()
    {
        ++layers;

        if (random.get(0, 1) == 0)
            canvas.beginLayer();
        else
            canvas.beginLayer(rect());
    }

    void endLayer()
    {
        --layers;
        canvas.endLayer();
    }

    void changeShadow()
    {
        if (random.get(0, 3) == 0)
        {
            canvas.clearShadow();
            return;
        }

        auto right = random.get(-0.6, 0.6) * width;
        auto up = random.get(-0.6, 0.6) * height;
        auto blurs = std::array {0.0, 0.7, 2.0, 6.5, 14.0, 45.0};
        auto blur = blurs[(std::size_t) random.get(0, 5)];
        auto red = unit();
        auto green = unit();
        auto blue = unit();
        auto alpha = random.get(0, 9) == 0 ? 0.003 : unit();
        canvas.setShadow({right, up}, blur, red, green, blue, alpha);
    }

    void step()
    {
        if (withShadows && random.get(0, 5) == 0)
            changeShadow();

        auto kind = random.get(0, 19);

        if (kind <= 2 && layers < deepest)
            beginLayer();
        else if (kind <= 4 && (layers > 0 || random.get(0, 9) == 0))
        {
            layers = std::max(layers, 1);
            endLayer();
        }
        else if (kind == 5)
            canvas.save();
        else if (kind == 6)
            canvas.restore();
        else if (kind == 7)
        {
            auto path = shape();
            canvas.clip(path, rule());
        }
        else if (kind == 8)
            canvas.setAlpha(unit());
        else if (kind <= 10)
            canvas.setBlendMode(mode());
        else if (kind == 11)
            drawGradient();
        else if (kind == 12)
            drawStroke();
        else if (kind == 13)
            drawGlyph();
        else if (kind == 14)
            canvas.fillRect(rect());
        else if (kind <= 16)
            setColour();
        else
        {
            auto path = shape();
            canvas.fill(path, rule());
        }
    }

    void draw()
    {
        for (auto steps = random.get(20, 70); steps > 0; --steps)
            step();

        while (layers > 0 && random.get(0, 20) != 0)
            endLayer();
    }

    CanvasType& canvas;
    Random random;
    int width;
    int height;
    bool withShadows;
    int layers = 0;
    int shadowedGradients = 0;
    bool isDrawn = true;
};

bool canDraw(const std::string& test, Backend backend)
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

template <typename CanvasType>
LayerScene<CanvasType> drawScene(
    CanvasType& canvas, unsigned seed, int width, int height, bool withShadows)
{
    auto scene = LayerScene<CanvasType> {canvas, seed, width, height, withShadows};
    scene.draw();
    return scene;
}

CoverageLimits tightLimits()
{
    auto limits = CoverageLimits {};
    limits.threadFuel = 512;
    limits.submissionFuel = 4096;
    limits.clipSlotWords = 4096;
    return limits;
}

void checkRandomLayers(const std::string& test,
                       Backend backend,
                       const CoverageLimits& limits,
                       int count,
                       bool withShadows)
{
    if (!canDraw(test, backend))
        return;

    auto identical = 0;
    auto refused = 0;
    auto layers = 0;
    auto shadows = 0;
    auto shadowedGradients = 0;
    auto first = std::string {};

    for (auto index = 0; index < count; ++index)
    {
        auto seed = 20261226u + (unsigned) index;
        auto sizes = Random {seed};
        auto width = sizes.get(1, 80);
        auto height = sizes.get(1, 80);
        auto expected = ColorCanvas {width, height};
        drawScene(expected, seed, width, height, withShadows);
        auto canvas = ComputeColorCanvas {width, height, backend, limits};
        auto drawn = drawScene(canvas, seed, width, height, withShadows);
        refused += drawn.isDrawn ? 0 : 1;
        shadowedGradients += drawn.shadowedGradients;
        layers += canvas.statistics().layers;
        shadows += canvas.statistics().shadows;

        if (canvas.getBitmap().pixels == expected.getBitmap().pixels)
            ++identical;
        else if (first.empty())
            first = "first differing seed " + std::to_string(seed);
    }

    Console::print(
        Strings::format("[exact] {} on {}: {} scenes, {} layers, {} shadows, {} "
                        "shadowed gradients, {} identical {}",
                        test,
                        backend == Backend::device ? "device" : "executor",
                        count,
                        layers,
                        shadows,
                        shadowedGradients,
                        identical,
                        first));
    nano::check(refused == 0, "every gradient is drawn");
    nano::check(layers > count, "the scenes have layers");
    nano::check(!withShadows || shadows > count, "the scenes have shadows");
    nano::check(!withShadows || shadowedGradients > 0,
                "the scenes have gradients under a shadow");
    nano::check(identical == count, "every scene is identical");
}

void checkRandomLayers(const std::string& test,
                       Backend backend,
                       int count,
                       bool withShadows = false)
{
    checkRandomLayers(test, backend, {}, count, withShadows);
    auto limits = tightLimits();

    if (withShadows)
        limits.submissionFuel = 1 << 16;

    checkRandomLayers(test, backend, limits, std::max(count / 40, 2), withShadows);
}

auto tQuickExecutorShadows =
    nano::test("Canvas/Compute/quick/executorRandomShadows") = []
{
    checkRandomLayers(
        "Canvas/Compute/quick/executorRandomShadows", Backend::executor, 20, true);
};

auto tQuickDeviceShadows =
    nano::test("Canvas/Compute/quick/deviceRandomShadows") = []
{
    checkRandomLayers(
        "Canvas/Compute/quick/deviceRandomShadows", Backend::device, 80, true);
};

auto tExecutorShadows = nano::test("Canvas/Compute/executorRandomShadows") = []
{
    checkRandomLayers(
        "Canvas/Compute/executorRandomShadows", Backend::executor, 200, true);
};

auto tDeviceShadows = nano::test("Canvas/Compute/deviceRandomShadows") = []
{
    checkRandomLayers(
        "Canvas/Compute/deviceRandomShadows", Backend::device, 800, true);
};

auto tQuickExecutor = nano::test("Canvas/Compute/quick/executorRandomLayers") = []
{
    checkRandomLayers(
        "Canvas/Compute/quick/executorRandomLayers", Backend::executor, 30);
};

auto tQuickDevice = nano::test("Canvas/Compute/quick/deviceRandomLayers") = []
{
    checkRandomLayers(
        "Canvas/Compute/quick/deviceRandomLayers", Backend::device, 100);
};

auto tExecutor = nano::test("Canvas/Compute/executorRandomLayers") = []
{
    checkRandomLayers("Canvas/Compute/executorRandomLayers", Backend::executor, 300);
};

auto tDevice = nano::test("Canvas/Compute/deviceRandomLayers") = []
{ checkRandomLayers("Canvas/Compute/deviceRandomLayers", Backend::device, 1500); };

auto tNoSubmissions = nano::test("Canvas/Compute/quick/layersShareABatch") = []
{
    auto canvas = ComputeColorCanvas {64, 64, Backend::executor};

    for (auto i = 0; i < 20; ++i)
    {
        canvas.setAlpha(0.5);
        canvas.beginLayer({(double) i, 2.0, 30.0, 40.0});
        canvas.fillRect({4.0, 4.0, 50.0, 50.0});
        canvas.beginLayer();
        canvas.fillRect({8.0, 8.0, 20.0, 20.0});
        canvas.endLayer();
        canvas.endLayer();
    }

    nano::check(canvas.statistics().layers == 40);
    nano::check(canvas.statistics().submissions == 1);
};
} // namespace ComputeLayerTests
