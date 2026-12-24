#include "GPUView.h"

#include <algorithm>
#include <cmath>

namespace eacp::GPU
{
void GPUView::render(Frame&) {}

void GPUView::update(Threads::FrameTime) {}

void GPUView::deviceRestored() {}

namespace
{
constexpr auto lowestRenderScale = 0.25f;
constexpr auto fullRenderScale = 1.f;

template <typename T>
bool assignGPUViewSetting(T& setting, T value)
{
    if (setting == value)
        return false;

    setting = value;
    return true;
}
} // namespace

float GPUView::clampRenderScale(float scale)
{
    if (std::isnan(scale))
        return fullRenderScale;

    return std::clamp(scale, lowestRenderScale, fullRenderScale);
}

int GPUView::sampleCount() const
{
    return settings.sampleCount;
}

void GPUView::setSampleCount(int count)
{
    if (assignGPUViewSetting(settings.sampleCount, count))
        settingChanged(GPUViewSettings::Field::SampleCount);
}

void GPUView::setDepth(bool enabled)
{
    setDepthStencil(enabled, enabled && settings.stencil);
}

bool GPUView::hasDepth() const
{
    return settings.depth;
}

void GPUView::setStencil(bool enabled)
{
    setDepthStencil(enabled || settings.depth, enabled);
}

bool GPUView::hasStencil() const
{
    return settings.stencil;
}

void GPUView::setDepthStencil(bool depth, bool stencil)
{
    const auto depthChanged = assignGPUViewSetting(settings.depth, depth);
    const auto stencilChanged = assignGPUViewSetting(settings.stencil, stencil);

    if (depthChanged || stencilChanged)
        settingChanged(GPUViewSettings::Field::DepthStencil);
}

void GPUView::setContinuous(bool continuous)
{
    if (assignGPUViewSetting(settings.continuous, continuous))
        settingChanged(GPUViewSettings::Field::Continuous);
}

bool GPUView::isContinuous() const
{
    return settings.continuous;
}

void GPUView::setReadableDrawable(bool readable)
{
    if (assignGPUViewSetting(settings.readableDrawable, readable))
        settingChanged(GPUViewSettings::Field::ReadableDrawable);
}

bool GPUView::hasReadableDrawable() const
{
    return settings.readableDrawable;
}

void GPUView::setTransparent(bool shouldBeTransparent)
{
    if (assignGPUViewSetting(settings.transparent, shouldBeTransparent))
        settingChanged(GPUViewSettings::Field::Transparent);
}

bool GPUView::isTransparent() const
{
    return settings.transparent;
}

void GPUView::setMaxFps(int fps)
{
    if (assignGPUViewSetting(settings.maxFps, fps))
        settingChanged(GPUViewSettings::Field::MaxFps);
}

int GPUView::maxFps() const
{
    return settings.maxFps;
}

void GPUView::setFramesInFlight(int count)
{
    if (assignGPUViewSetting(settings.framesInFlight, clampFramesInFlight(count)))
        settingChanged(GPUViewSettings::Field::FramesInFlight);
}

int GPUView::framesInFlight() const
{
    return settings.framesInFlight;
}

void GPUView::setRenderScale(float scale)
{
    if (!assignGPUViewSetting(settings.renderScale, clampRenderScale(scale)))
        return;

    settingChanged(GPUViewSettings::Field::RenderScale);
    repaint();
}

float GPUView::renderScale() const
{
    return settings.renderScale;
}

void GPUView::setPresentPacing(PresentPacing pacing)
{
    if (assignGPUViewSetting(settings.presentPacing, pacing))
        settingChanged(GPUViewSettings::Field::PresentPacing);
}

PresentPacing GPUView::presentPacing() const
{
    return settings.presentPacing;
}
} // namespace eacp::GPU
