#include "Common.h"

#include <eacp/TestSupport/Pixels.h>
#include <eacp/Text/CanvasGlyphs.h>
#include <eacp/UI/Render/CanvasMask.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <limits>

using namespace nano;
using namespace eacp;
using namespace eacp::UI;
using namespace eacp::Testing;

namespace UICanvasMaskTests
{
namespace
{
constexpr auto infinity = std::numeric_limits<float>::infinity();
constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
constexpr auto largestFloat = std::numeric_limits<float>::max();
constexpr auto largestSide = (float) Text::largestCanvasMaskSide;

GPUWidgets::Path triangleTo(const Point& far)
{
    auto path = GPUWidgets::Path {};
    path.moveTo({2.f, 2.f});
    path.lineTo(far);
    path.lineTo({2.f, 30.f});
    path.close();

    return path;
}

CanvasMask fillOf(const GPUWidgets::Path& path, float scale = 1.f)
{
    auto mask = CanvasMask {};
    mask.setFill(path, GPUWidgets::FillRule::NonZero, scale, {});

    return mask;
}

CanvasMask strokeOf(const GPUWidgets::Path& path, float width)
{
    auto style = GPUWidgets::StrokeStyle {};
    style.width = width;

    auto mask = CanvasMask {};
    mask.setStroke(path, style, 1.f, {});

    return mask;
}

Vector<CanvasMask> masksOf(const GPUWidgets::Path& path)
{
    return {
        fillOf(path), fillOf(path, 2.f), strokeOf(path, 1.f), strokeOf(path, 4.f)};
}

Vector<Point> pointsWith(float coordinate)
{
    return {{coordinate, 10.f}, {10.f, coordinate}, {coordinate, coordinate}};
}

bool holdsNothing(const CanvasMask& mask)
{
    auto bounds = mask.getCoveredBounds();

    return mask.isEmpty() && mask.getWidth() == 0 && mask.getHeight() == 0
           && bounds.w == 0.f && bounds.h == 0.f;
}

struct MaskedShape final : Component
{
    MaskedShape()
    {
        shape.setBacking(PathShape::Backing::Mask);
        shape.setRenderer(PathRenderer::Canvas);
    }

    void paint(UI::Graphics& g) override
    {
        g.setColour(eacp::Graphics::Color {1.f, 0.f, 0.f});
        g.fillPath(shape);
    }

    PathShape shape {*this};
};
} // namespace

auto tNotFinite = test("UICanvasMask/aPathThatIsNotFiniteDrawsNothing") = []
{
    for (auto bad: {notANumber, infinity, -infinity})
    {
        for (const auto& point: pointsWith(bad))
        {
            for (const auto& mask: masksOf(triangleTo(point)))
            {
                check(holdsNothing(mask));
                check(!mask.isTooLarge());
            }
        }
    }
};

auto tHuge = test("UICanvasMask/aHugePathIsTooLarge") = []
{
    for (auto reach: {1e5f, 1e9f, -1e9f, 1e18f, -1e18f, largestFloat, -largestFloat})
    {
        for (const auto& point: pointsWith(reach))
        {
            for (const auto& mask: masksOf(triangleTo(point)))
            {
                check(holdsNothing(mask));
                check(mask.isTooLarge());
            }
        }
    }

    check(fillOf(triangleTo({largestFloat, 10.f}), largestFloat).isTooLarge());
    check(strokeOf(triangleTo({30.f, 10.f}), 1e9f).isTooLarge());
};

auto tLargestSide = test("UICanvasMask/theLargestSideIsHeld") = []
{
    auto barOf = [](float length)
    {
        auto path = GPUWidgets::Path {};
        path.addRect({0.f, 0.f, length, 4.f});
        return path;
    };

    auto held = fillOf(barOf(largestSide));

    check(!held.isTooLarge());
    check(held.getWidth() == Text::largestCanvasMaskSide + 2);
    check(held.getHeight() == 6);
    check(fillOf(barOf(largestSide + 1.f)).isTooLarge());
};

auto tFar = test("UICanvasMask/aSmallPathFarAwayKeepsItsSize") = []
{
    auto path = GPUWidgets::Path {};
    path.addRect({1e9f, -1e9f, 64.f, 128.f});

    auto mask = fillOf(path);

    check(mask.getWidth() == 66 && mask.getHeight() == 130);
};

auto tOrdinary = test("UICanvasMask/anOrdinaryPathFitsItsPixels") = []
{
    auto path = GPUWidgets::Path {};
    path.addRect({2.25f, 3.f, 10.5f, 20.f});

    auto mask = CanvasMask {};
    auto style = GPUWidgets::StrokeStyle {};

    mask.setFill(triangleTo({1e9f, 0.f}), GPUWidgets::FillRule::NonZero, 1.f, {});
    mask.setFill(path, GPUWidgets::FillRule::NonZero, 1.f, {});

    auto bounds = mask.getCoveredBounds();

    check(!mask.isEmpty() && !mask.isTooLarge());
    check(mask.getWidth() == 13 && mask.getHeight() == 22);
    check(bounds.x == 1.f && bounds.y == 2.f && bounds.w == 13.f
          && bounds.h == 22.f);

    auto rasterizer = Canvas::ParallelRasterizer {};
    auto coverage = rasterizer.rasterize({mask.getRequest()});
    auto whole = std::ranges::count(coverage[0].pixels, (std::uint8_t) 255);

    check(whole == 9 * 20);

    style.width = 2.f;
    mask.setStroke(path, style, 1.f, {});

    check(!mask.isEmpty() && !mask.isTooLarge());
};

auto tDropped = test("UICanvasMask/aShapeRecoversFromABadPath") = []
{
    if (!hasDevice())
        return;

    auto root = Component {};
    auto masked = MaskedShape {};
    auto host = ComponentHost {};

    settle(host, root, 60.f);
    root.addAndMakeVisible(masked);
    masked.setBounds({0.f, 0.f, 60.f, 60.f});

    auto inkOf = [&](const GPUWidgets::Path& path)
    {
        masked.shape.setPath(path);
        return countPixels(host.renderToImage(1.f), isRed);
    };

    auto ordinary = triangleTo({40.f, 10.f});
    auto ink = inkOf(ordinary);

    check(ink > 100);

    for (auto bad: {notANumber, infinity, 1e5f, 1e9f, 1e18f, largestFloat})
    {
        check(inkOf(triangleTo({bad, 10.f})) == 0);
        check(masked.shape.isEmpty());
        check(masked.shape.getBounds().isEmpty());
        check(masked.shape.wasDropped() == std::isfinite(bad));

        check(inkOf(ordinary) == ink);
        check(!masked.shape.wasDropped());
    }
};
} // namespace UICanvasMaskTests
