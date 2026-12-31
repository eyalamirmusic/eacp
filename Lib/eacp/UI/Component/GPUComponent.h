#pragma once

#include "../Render/Layer.h"
#include "Component.h"

#include <eacp/GPU/Frame/Frame.h>
#include <eacp/Graphics/Helpers/DisplayLink.h>
#include <eacp/Graphics/Helpers/FramePacer.h>

#include <cstdint>
#include <optional>
#include <string>

namespace eacp::UI
{
// A GPUView's render(Frame&) into a texture of its own, composited by the host.
// render() runs only while some of it is on screen; see UI/README.md.
class GPUComponent : public Component
{
public:
    GPUComponent();
    ~GPUComponent() override;

    virtual void render(GPU::Frame&);

    // Each paced tick while continuous, even off screen; before its render().
    virtual void update(Threads::FrameTime);

    // A pipeline drawing here must use this sampleCount. 1 by default.
    int sampleCount() const;
    void setSampleCount(int count);

    // Turning depth off drops the stencil too.
    void setDepth(bool enabled);
    bool hasDepth() const;

    // Turning the stencil on brings depth with it.
    void setStencil(bool enabled);
    bool hasStencil() const;

    // Off by default (opaque). On, the colour is taken as premultiplied.
    void setTransparent(bool shouldBeTransparent);
    bool isTransparent() const;

    void setContinuous(bool shouldBeContinuous);
    bool isContinuous() const;

    // Zero (the default) follows the host's clock.
    void setMaxFps(int fps);
    int maxFps() const;

    // Applied at composite time, so neither re-renders.
    void setOpacity(float newOpacity);
    float getOpacity() const;
    void setTransform(const GPUWidgets::AffineTransform& newTransform);

    float backingScale() const;

    GPU::PixelFormat colorFormat() const;

    // As of the last frame. Culled: showing but clipped out or of zero size.
    // Hidden: not showing.
    bool wasCulledLastFrame() const;
    bool wasHiddenLastFrame() const;

    bool isOnScreen() const;

    // In local coordinates, as of the last frame.
    Rect getVisibleBounds() const;

    int getRenderCount() const;

    // Labels this component's passes in Device::lastFrameTimings(). Off by
    // default.
    void setGpuTiming(bool shouldTime);
    bool isGpuTiming() const;

    // From the latest timed frame, which arrives frames late. Zero while
    // timing is off or unsupported.
    double lastGpuMilliseconds() const;

    const Layer& getLayer() const;

    // Before the first render() at a new scale; not for the first scale.
    std::function<void(float)> onBackingScaleChanged = [](float) {};

    // After the device was lost and replaced (Windows only): recreate
    // resources made on the old device. A render follows.
    std::function<void()> onDeviceRestored = [] {};

protected:
    // Renders the host's frame now, or at the next frame if it cannot present.
    void renderNow();

    // Before render(), the first time and whenever the target's format,
    // samples, depth or stencil change, and after a device restore.
    virtual void targetChanged(GPU::Frame& frame);

    // isOnScreen() or wasHiddenLastFrame() changed. Called while a frame is drawn,
    // and when this leaves its host.
    virtual void visibilityChanged();

private:
    friend class ComponentHost;

    enum class Visibility
    {
        OnScreen,
        Culled,
        Hidden
    };

    struct TargetShape
    {
        int samples = 0;
        bool depth = false;
        bool stencil = false;
        GPU::TextureFormat format = GPU::TextureFormat::BGRA8Unorm;

        bool operator==(const TargetShape&) const = default;
    };

    void paint(Graphics& g) final;
    bool advanceAnimation(double seconds) final;

    void renderFrame(GPU::Frame& frame, const GPU::Texture& target);
    void resumeIfContinuous();
    void setVisibility(const Rect& visibleLocalBounds);
    void setVisibility(Visibility newVisibility);
    void markHidden();
    std::string_view timingLabel() const;
    void collectGpuTime() const;
    bool isOwnPass(std::string_view label) const;

    Layer layer;
    Threads::FramePacer pacer;

    bool continuous = false;
    double clock = 0.0;
    double sinceLastUpdate = 0.0;

    Visibility visibility = Visibility::Hidden;
    Rect visibleBounds;

    float renderedScale = 0.f;
    int renders = 0;

    std::optional<TargetShape> renderedTarget;

    std::string gpuLabel;
    bool gpuTiming = false;
    mutable double gpuMilliseconds = 0.0;
    mutable std::uint64_t timedFrame = 0;
};
} // namespace eacp::UI
