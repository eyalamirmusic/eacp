#pragma once

#include "../Path/PathRasterizer.h"

#include <eacp/Core/Utils/Pimpl.h>
#include <eacp/GPU/View/GPUView.h>

#include <functional>

namespace eacp::GPU
{
class Frame;
}

namespace eacp::GPUWidgets
{
// A GPU-rendered view that fills a Path through the analytic coverage kernel:
// PathRasterizer computes the exact fraction of each device pixel the path covers
// and CoverageShader paints the fill colour through that mask. The sibling of
// PathView, which ear-clips and multisamples instead.
//
// The path is authored in the view's local points by a builder that is handed the
// local bounds, and is rebuilt and rasterized again whenever the bounds or the
// backing scale change, so the mask is always one texel per physical pixel. The
// view is single-sampled on purpose: every smooth edge is the kernel's arithmetic.
class CoveragePathView : public GPU::GPUView
{
public:
    using PathBuilder = std::function<Path(const Graphics::Rect& localBounds)>;

    CoveragePathView();
    ~CoveragePathView() override;

    // What the view fills, built from its local bounds. Called again on the next
    // render and on every later change of size or backing scale.
    void setPathBuilder(PathBuilder builderToUse);

    // How overlapping contours are filled (non-zero by default).
    void setFillRule(FillRule rule);

    // The colour painted through the coverage mask (opaque white by default).
    void setFillColor(const Graphics::Color& color);

    // Colour the view is cleared to before the path is painted.
    void setBackgroundColor(const Graphics::Color& color);

    void render(GPU::Frame& frame) override;

private:
    struct Impl;
    Pimpl<Impl> impl;
};
} // namespace eacp::GPUWidgets
