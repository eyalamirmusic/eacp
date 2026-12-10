#include <eacp/GPUWidgets/GPUWidgets.h>

#include <Gallery/Demo.h>
#include <Gallery/PanelLabels.h>

namespace PathStrokeDemo
{
using namespace eacp;

// Stroking through the coverage kernel, next to the platform's own stroker.
//
//   left    strokeToFill + PathRasterizer - the stroke turned into a fill and
//           rasterized single-sampled, so nothing but the arithmetic is
//           smoothing those edges
//   middle  Graphics::Context::strokePath - CoreGraphics here, Direct2D on
//           Windows, the standard to beat
//   right   the joins and caps, which the middle panel cannot draw: the
//           platform Context takes a line width and nothing else, so there is
//           no honest way to put them side by side
//
// The two compared panels stroke identical geometry with a miter join and a
// butt cap, which is what the platform does when it is not told otherwise.

namespace
{
constexpr auto background = Graphics::Color::gray(0.09f);
constexpr auto ink = Graphics::Color {0.98f, 0.72f, 0.24f};
constexpr auto headerHeight = 34.f;
constexpr auto strokeWidth = 9.f;

// Sharp corners, a smooth curve, and a closed contour - between them every case
// a join has to handle, and the curve is where a stroker that leaves gaps
// between its segment quads gives itself away as a row of spokes.
template <typename PathType>
PathType comparedShapes(const Graphics::Rect& panel)
{
    auto path = PathType {};

    auto left = panel.w * 0.12f;
    auto right = panel.w * 0.88f;
    auto span = right - left;

    auto zigTop = panel.h * 0.08f;
    auto zigBottom = panel.h * 0.24f;

    path.moveTo({left, zigBottom});

    for (auto i = 1; i <= 5; ++i)
        path.lineTo(
            {left + span * (float) i / 5.f, i % 2 == 0 ? zigBottom : zigTop});

    auto waveY = panel.h * 0.44f;
    auto waveHeight = panel.h * 0.13f;

    path.moveTo({left, waveY});
    path.cubicTo(left + span * 0.3f,
                 waveY - waveHeight,
                 left + span * 0.7f,
                 waveY + waveHeight,
                 right,
                 waveY);

    auto boxHeight = panel.h * 0.22f;
    path.addRoundedRect({left, panel.h * 0.66f, span, boxHeight}, boxHeight * 0.3f);

    return path;
}

Graphics::WindowOptions windowOptions()
{
    auto options = Graphics::WindowOptions {};
    options.width = 1122;
    options.height = 620;
    options.title = "eacp - Path Stroke";
    options.minWidth = 780;
    options.minHeight = 440;
    return options;
}
} // namespace

// The platform's panel, stroking the same geometry through the same Context
// every non-GPU eacp view draws with.
struct PlatformPanel final : Graphics::View
{
    void paint(Graphics::Context& g) override
    {
        auto bounds = getLocalBounds();

        g.setColor(background);
        g.fillRect(bounds);

        g.setColor(ink);
        g.setLineWidth(strokeWidth);
        g.strokePath(comparedShapes<Graphics::Path>(bounds));
    }

    void resized() override { repaint(); }
};

struct PathStrokeRoot final : Graphics::View
{
    PathStrokeRoot()
    {
        coverage.setPathBuilder(
            [](const Graphics::Rect& panel)
            {
                return GPUWidgets::strokeToFill(
                    comparedShapes<GPUWidgets::Path>(panel),
                    {strokeWidth,
                     GPUWidgets::LineCap::Butt,
                     GPUWidgets::LineJoin::Miter});
            });

        variants.setPathBuilder(sampler);

        for (auto* panel: {&coverage, &variants})
        {
            panel->setFillColor(ink);
            panel->setBackgroundColor(background);
        }

        addChildren({coverage, platform, variants, labels});
    }

    // Every join against every cap, on a chevron of about fifty degrees - open
    // enough that a miter is still inside the limit, so the three joins come out
    // as three plainly different corners rather than as three bevels.
    static GPUWidgets::Path sampler(const Graphics::Rect& panel)
    {
        const GPUWidgets::LineJoin joins[] = {GPUWidgets::LineJoin::Miter,
                                              GPUWidgets::LineJoin::Round,
                                              GPUWidgets::LineJoin::Bevel};

        const GPUWidgets::LineCap caps[] = {GPUWidgets::LineCap::Butt,
                                            GPUWidgets::LineCap::Round,
                                            GPUWidgets::LineCap::Square};

        auto out = GPUWidgets::Path {};
        auto rowHeight = panel.h / 3.4f;
        auto left = panel.w * 0.16f;
        auto right = panel.w * 0.84f;

        for (auto row = 0; row < 3; ++row)
        {
            auto top = panel.h * 0.06f + (float) row * rowHeight;

            auto tipX = left + (right - left) * 0.55f;

            auto arrow = GPUWidgets::Path {};
            arrow.moveTo({left, top});
            arrow.lineTo({tipX, top + rowHeight * 0.35f});
            arrow.lineTo({left, top + rowHeight * 0.70f});

            auto stroked = GPUWidgets::strokeToFill(
                arrow, {strokeWidth, caps[row], joins[row], 4.f});

            for (const auto& sub: stroked.getSubPaths())
            {
                auto first = true;

                for (const auto& point: sub.points)
                {
                    if (first)
                        out.moveTo(point);
                    else
                        out.lineTo(point);

                    first = false;
                }

                out.close();
            }
        }

        return out;
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        auto panel = bounds.w / 3.f;
        auto height = bounds.h - headerHeight;

        coverage.setBounds({0.f, headerHeight, panel, height});
        platform.setBounds({panel, headerHeight, panel, height});
        variants.setBounds({panel * 2.f, headerHeight, panel, height});
        labels.setBounds({0.f, 0.f, bounds.w, headerHeight});
    }

    void paint(Graphics::Context& g) override
    {
        g.setColor(background);
        g.fillRect(getLocalBounds());
    }

    // The coverage panels are single-sampled on purpose: MSAA on them would be
    // smoothing the quad's own axis-aligned edges while taking credit for the
    // mask's.
    GPUWidgets::CoveragePathView coverage;
    PlatformPanel platform;
    GPUWidgets::CoveragePathView variants;

    Gallery::PanelLabels labels {
        {{"compute coverage"}, {"CoreGraphics"}, {"joins and caps"}},
        Gallery::PanelLabelAlignment::Left};
};

} // namespace PathStrokeDemo

EACP_DEMO(PathStroke)
{
    return Graphics::runWindowedApp<PathStrokeRoot>(windowOptions());
}
