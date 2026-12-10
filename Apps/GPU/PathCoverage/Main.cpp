#include <eacp/GPUWidgets/GPUWidgets.h>

#include <Gallery/Demo.h>

#include <algorithm>
#include <cmath>

namespace PathCoverageDemo
{
using namespace eacp;
using namespace GPU;

// Analytic coverage, computed in a kernel: PathRasterizer walks a path's
// segments once per pixel and writes the exact fraction of that pixel the path
// covers, which CoverageShader then paints a colour through.
//
// The same self-intersecting star is rasterized twice, under each fill rule -
// non-zero on the left, where the winding never cancels and the middle is
// solid; even-odd on the right, where it does and the middle is a pentagonal
// hole. That is the fill rule doing something no amount of tessellation quality
// would show.
//
// The view is deliberately single-sampled: every smooth edge here is the
// kernel's arithmetic, with no multisampling anywhere in the pipeline to
// flatter it.

namespace
{
constexpr auto background = Graphics::Color::gray(0.09f);
constexpr auto fill = Graphics::Color {0.98f, 0.72f, 0.24f};

// A five-pointed star traced in one stroke, every second vertex - so the
// outline crosses itself and the two fill rules disagree about the middle.
GPUWidgets::Path makeStar(const Graphics::Point& centre, float radius)
{
    constexpr auto points = 5;
    auto path = GPUWidgets::Path {};

    for (auto i = 0; i < points; ++i)
    {
        auto turn = (float) (i * 2 % points) / (float) points;
        auto angle = turn * 2.f * GPUWidgets::pi - GPUWidgets::pi * 0.5f;

        auto vertex = Graphics::Point {centre.x + std::cos(angle) * radius,
                                       centre.y + std::sin(angle) * radius};

        if (i == 0)
            path.moveTo(vertex);
        else
            path.lineTo(vertex);
    }

    path.close();
    return path;
}

Graphics::WindowOptions windowOptions()
{
    auto options = Graphics::WindowOptions {};
    options.width = 900;
    options.height = 500;
    options.title = "eacp - Path Coverage";
    options.minWidth = 320;
    options.minHeight = 240;
    return options;
}
} // namespace

GPUWidgets::Path centredStar(const Graphics::Rect& panel)
{
    auto radius = std::min(panel.w, panel.h) * 0.38f;
    return makeStar({panel.w * 0.5f, panel.h * 0.5f}, radius);
}

struct PathCoverageView final : Graphics::View
{
    PathCoverageView()
    {
        setUp(nonZero, GPUWidgets::FillRule::NonZero);
        setUp(evenOdd, GPUWidgets::FillRule::EvenOdd);

        addChildren({nonZero, evenOdd});
    }

    static void setUp(GPUWidgets::CoveragePathView& panel, GPUWidgets::FillRule rule)
    {
        panel.setPathBuilder(centredStar);
        panel.setFillRule(rule);
        panel.setFillColor(fill);
        panel.setBackgroundColor(background);
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        auto panel = bounds.w * 0.5f;

        nonZero.setBounds({0.f, 0.f, panel, bounds.h});
        evenOdd.setBounds({panel, 0.f, panel, bounds.h});
    }

    GPUWidgets::CoveragePathView nonZero;
    GPUWidgets::CoveragePathView evenOdd;
};

} // namespace PathCoverageDemo

EACP_DEMO(PathCoverage)
{
    return Graphics::runWindowedApp<PathCoverageView>(windowOptions());
}
