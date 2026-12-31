#pragma once

#include "../Common.h"
#include "GPUViewSettings.h"

#include <eacp/Core/Utils/Pimpl.h>
#include <eacp/Graphics/Helpers/DisplayLink.h>
#include <eacp/Graphics/View/View.h>

#include <functional>

namespace eacp::GPU
{
class Frame;
struct OffscreenTarget;

// Renders on demand after repaint(), or every refresh in continuous mode.
class GPUView : public Graphics::View
{
public:
    GPUView();
    ~GPUView() override;

    virtual void render(Frame&);

    // Called once per refresh in continuous mode, before render().
    virtual void update(Threads::FrameTime);

    // A subclass overriding resized() or backingScaleChanged() calls neither base.
    void resizeStarted() override;
    void resizeFinished() override;

    // Defaults to 4 (1 on Linux and the web); match RenderPipelineDescriptor::sampleCount to it.
    int sampleCount() const;
    void setSampleCount(int count);

    void setDepth(bool enabled);
    bool hasDepth() const;

    // Turns depth on with it; turning depth off drops the stencil plane too.
    void setStencil(bool enabled);
    bool hasStencil() const;

    // On macOS continuous mode pauses while the window cannot be seen.
    void setContinuous(bool continuous);
    bool isContinuous() const;

    // Needed by Frame::copyDrawable and window screenshots. Off by default.
    void setReadableDrawable(bool readable);
    bool hasReadableDrawable() const;

    // Lets alpha reach what is beneath the view. Off by default (opaque).
    void setTransparent(bool shouldBeTransparent);
    bool isTransparent() const;

    // Caps continuous mode's rate; 0 (the default) renders every refresh.
    void setMaxFps(int fps);
    int maxFps() const;

    // Clamped to what the backend allows. Set before the first frame.
    void setFramesInFlight(int count);
    int framesInFlight() const;

    // Clamped to [0.25, 1]. GPU/README.md, "Rendering fewer pixels than the
    // view covers".
    void setRenderScale(float scale);
    float renderScale() const;

    // Device pixels per logical point.
    float backingScale() const;

    // Not called for the initial scale.
    std::function<void(float)> onBackingScaleChanged = [](float) {};

    // Windows only. Recreate app-owned Buffers and pipelines here.
    std::function<void()> onDeviceRestored = [] {};

    // Callable from inside another view's render(), with no pass open there.
    // Returns false when there is no drawable to render into.
    bool renderFrame(const std::function<void(Frame&)>& draw);

    // Draws render() into textures of the caller's, window or none, with
    // backingScale() answering `scale`. They must fit the view's sampleCount,
    // depth and stencil.
    void renderOffscreen(const OffscreenTarget& target, float scale);

protected:
    // Renders and presents one frame now, on the main thread.
    void renderNow();

    // Called just before onDeviceRestored. Windows only.
    virtual void deviceRestored();

private:
    void paint(Graphics::Context&) final;

    Graphics::Image renderNativeContent(float scale) final;

    bool renderNativeContentToTarget(void* nativeTarget, float scale) final;

    Graphics::NativeRenderResult renderNativeContentToTargetAsync(
        void* nativeTarget,
        float scale,
        const std::function<void(bool)>& done) final;

    static GPUViewSettings defaultSettings();
    static int clampFramesInFlight(int count);
    static float clampRenderScale(float scale);

    void setDepthStencil(bool depth, bool stencil);

    // Runs after the setting is stored, only when its value changed.
    void settingChanged(GPUViewSettings::Field);

    float snapshotScale = 0.f;
    GPUViewSettings settings = defaultSettings();

    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
