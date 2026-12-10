#include "CoveragePathView.h"

#include "CoverageShader.h"

#include <eacp/GPU/Frame/Frame.h>

namespace eacp::GPUWidgets
{
struct CoveragePathView::Impl
{
    PathRasterizer rasterizer;
    CoverageShader quad;

    PathBuilder builder = [](const Graphics::Rect&) { return Path {}; };
    FillRule fillRule = FillRule::NonZero;
    Graphics::Color fillColor = Graphics::Color::white();
    Graphics::Color backgroundColor {0.08f, 0.09f, 0.12f, 1.0f};

    Graphics::Rect builtBounds;
    float builtScale = 0.f;
    bool dirty = true;
};

CoveragePathView::CoveragePathView()
{
    setSampleCount(1);
    impl->quad.prepareQuad(sampleCount());
}

CoveragePathView::~CoveragePathView() = default;

void CoveragePathView::setPathBuilder(PathBuilder builderToUse)
{
    impl->builder = std::move(builderToUse);
    impl->dirty = true;
    repaint();
}

void CoveragePathView::setFillRule(FillRule rule)
{
    impl->fillRule = rule;
    impl->dirty = true;
    repaint();
}

void CoveragePathView::setFillColor(const Graphics::Color& color)
{
    impl->fillColor = color;
    repaint();
}

void CoveragePathView::setBackgroundColor(const Graphics::Color& color)
{
    impl->backgroundColor = color;
    repaint();
}

void CoveragePathView::render(GPU::Frame& frame)
{
    auto& state = *impl;
    auto bounds = getLocalBounds();
    auto scale = backingScale();

    if (state.dirty || bounds.w != state.builtBounds.w
        || bounds.h != state.builtBounds.h || scale != state.builtScale)
    {
        state.builtBounds = bounds;
        state.builtScale = scale;
        state.dirty = false;

        state.rasterizer.setScale(scale);
        state.rasterizer.setPath(state.builder(bounds), state.fillRule);
    }

    {
        auto compute = frame.beginCompute();
        state.rasterizer.dispatch(compute);
    }

    auto pass = frame.beginPass({state.backgroundColor});

    if (state.rasterizer.isEmpty())
        return;

    const auto& mask = state.rasterizer.getCoverage();
    auto covered = state.rasterizer.getCoveredBounds();

    state.quad.setViewport(bounds.w * scale, bounds.h * scale);
    state.quad.drawMask(pass,
                        mask,
                        {covered.x * scale,
                         covered.y * scale,
                         (float) mask.width(),
                         (float) mask.height()},
                        state.fillColor);
}
} // namespace eacp::GPUWidgets
