#include "ImmediateCanvas.h"

#include <cassert>

namespace eacp::UI
{
ImmediateCanvas::ImmediateCanvas(float textPointSize, int sampleCountToUse)
    : textRenderer(textPointSize)
    , sampleCount(sampleCountToUse)
{
    textRenderer.setSampleCount(sampleCount);
}

bool ImmediateCanvas::begin(GPU::Frame& frame,
                            GPU::RenderPass& passToUse,
                            const AffineTransform& view)
{
    auto size = frame.logicalSize();
    auto scale = frame.backingScale();

    if (size.x <= 0.f || size.y <= 0.f)
        return false;

    if (!batch)
        batch.emplace(atlas, ramps, size, scale, sampleCount);

    batch->setLogicalSize(size);
    batch->setPixelScale(scale);
    batch->begin(passToUse, view);

    textRenderer.setViewport(size, scale);
    textRenderer.begin();

    pass = &passToUse;
    return true;
}

void ImmediateCanvas::end()
{
    if (pass == nullptr)
        return;

    batch->end();
    textRenderer.flush(*pass);
    pass = nullptr;
}

ShapeBatch& ImmediateCanvas::shapes()
{
    assert(batch);
    return *batch;
}

Text::TextRenderer& ImmediateCanvas::text()
{
    return textRenderer;
}
} // namespace eacp::UI
