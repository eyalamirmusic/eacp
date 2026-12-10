#include <eacp/GPUWidgets/GPUWidgets.h>

#include <Gallery/Demo.h>
#include <Gallery/PanelLabels.h>

#include <algorithm>

namespace PathQualityDemo
{
using namespace eacp;

// The same two shapes, filled three ways, in one window:
//
//   left    PathRasterizer - coverage computed per pixel in a kernel, drawn
//           through a single-sampled quad, so nothing but the arithmetic is
//           smoothing those edges
//   middle  PathView - the path ear-clipped into triangles and rasterized with
//           4x MSAA, which is what eacp had before this
//   right   Graphics::Context::fillPath - the platform's own path rasterizer
//           (CoreGraphics here, Direct2D on Windows), the standard to beat
//
// A rounded rectangle and an ellipse, because between them they cover every
// case a UI actually asks for: long straight edges, near-horizontal and
// near-vertical curvature where quantisation shows worst, and everything in
// between. Both are simple polygons, so the ear clipper handles them and the
// comparison stays about antialiasing rather than about which renderer can
// tessellate what.

namespace
{
constexpr auto background = Graphics::Color::gray(0.09f);
constexpr auto fill = Graphics::Color {0.98f, 0.72f, 0.24f};
constexpr auto headerHeight = 34.f;

// Panel-local geometry, identical in all three, so a screenshot lines the
// shapes up column to column and the difference on screen is the difference in
// rasterization.
Graphics::Rect roundedRectFor(const Graphics::Rect& panel)
{
    return {panel.w * 0.08f, panel.h * 0.05f, panel.w * 0.84f, panel.h * 0.30f};
}

Graphics::Rect ellipseFor(const Graphics::Rect& panel)
{
    auto size = std::min(panel.w * 0.72f, panel.h * 0.48f);
    return {(panel.w - size) * 0.5f, panel.h * 0.44f, size, size};
}

template <typename PathType>
PathType makeShapes(const Graphics::Rect& panel)
{
    auto rounded = roundedRectFor(panel);

    auto path = PathType {};
    path.addRoundedRect(rounded, rounded.h * 0.34f);
    path.addEllipse(ellipseFor(panel));
    return path;
}

Graphics::WindowOptions windowOptions()
{
    auto options = Graphics::WindowOptions {};
    options.width = 1080;
    options.height = 640;
    options.title = "eacp - Path Quality";
    options.minWidth = 640;
    options.minHeight = 400;
    return options;
}
} // namespace

// The platform's panel. An ordinary View, so its pixels come from the same
// CoreGraphics that draws every other non-GPU eacp view.
struct PlatformPanel final : Graphics::View
{
    void paint(Graphics::Context& g) override
    {
        auto bounds = getLocalBounds();

        g.setColor(background);
        g.fillRect(bounds);

        g.setColor(fill);
        g.fillPath(makeShapes<Graphics::Path>(bounds));
    }

    void resized() override { repaint(); }
};

struct PathQualityRoot final : Graphics::View
{
    PathQualityRoot()
    {
        coverage.setPathBuilder(makeShapes<GPUWidgets::Path>);
        coverage.setFillColor(fill);
        coverage.setBackgroundColor(background);

        tessellated.setFillColor(fill);
        tessellated.setBackgroundColor(background);

        addChildren({coverage, tessellated, platform, labels});
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        auto panel = bounds.w / 3.f;
        auto height = bounds.h - headerHeight;

        coverage.setBounds({0.f, headerHeight, panel, height});
        tessellated.setBounds({panel, headerHeight, panel, height});
        platform.setBounds({panel * 2.f, headerHeight, panel, height});
        labels.setBounds({0.f, 0.f, bounds.w, headerHeight});

        tessellated.setPath(makeShapes<GPUWidgets::Path>({0.f, 0.f, panel, height}));
    }

    void paint(Graphics::Context& g) override
    {
        g.setColor(background);
        g.fillRect(getLocalBounds());
    }

    // The kernel's panel is single-sampled on purpose: MSAA on it would be
    // smoothing the quad's own axis-aligned edges while taking credit for the
    // mask's.
    GPUWidgets::CoveragePathView coverage;
    GPUWidgets::PathView tessellated;
    PlatformPanel platform;

    Gallery::PanelLabels labels {
        {{"compute coverage"}, {"ear clip + 4x MSAA"}, {"CoreGraphics"}},
        Gallery::PanelLabelAlignment::Left};
};

} // namespace PathQualityDemo

EACP_DEMO(PathQuality)
{
    return Graphics::runWindowedApp<PathQualityRoot>(windowOptions());
}
