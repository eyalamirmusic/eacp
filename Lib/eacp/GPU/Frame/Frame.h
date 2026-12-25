#pragma once

#include "../CommandBuffer/Copy.h"
#include "../RayTracing/AccelerationStructure.h"
#include "ComputePass.h"
#include "RenderPass.h"

#include <span>
#include <string_view>

namespace eacp::GPU
{
class Device;
class Frame;

// The load and store of a pass's depth and stencil planes, which move together.
enum class DepthAction
{
    // Clear on entry, discard on exit.
    Clear,

    // Clear on entry, keep on exit, for a later Resume pass.
    Keep,

    // Load what a Keep or Resume pass left, and keep it again.
    Resume
};

// Another render target's depth plane, attached at `level` and from `slice`.
struct DepthTarget
{
    const Texture* texture = nullptr;
    int level = 0;
    int slice = 0;
};

struct RenderPassDescriptor
{
    Graphics::Color clearColor = Graphics::Color::black();
    bool clear = true;

    // Times the pass in Device::lastFrameTimings(); unlabelled passes are not
    // timed. Copied as the pass begins.
    std::string_view label = {};

    // Read only by a pass whose depthAction clears.
    unsigned char clearStencil = 0;

    // In [0, 1]; read only by a pass whose depthAction clears.
    float clearDepth = 1.f;

    DepthAction depthAction = DepthAction::Clear;

    // Texture-target passes only; empty means the first colour target's plane.
    DepthTarget depthTarget = {};

    // Must outlive the frame. An invalid set is ignored and its queries refused.
    OcclusionQueries* occlusionQueries = nullptr;
};

struct ColorTarget
{
    const Texture* texture = nullptr;
    Graphics::Color clearColor = Graphics::Color::black();
    bool clear = true;

    int level = 0;
    int slice = 0;
    int layerCount = 1;
};

// A Frame built from one commits and waits on destruction, and never presents.
struct OffscreenTarget
{
    void* colorTexture = nullptr;
    void* msaaTexture = nullptr;
    void* depthTexture = nullptr;
};

struct FrameNesting
{
    Frame* outer = nullptr;
    int timerSlot = -1;
};

// Presents the drawable and commits the command buffer on destruction.
class Frame
{
public:
    Frame(Device& device,
          void* drawable,
          void* msaaTexture,
          void* depthTexture,
          float backingScaleToUse = 1.f);

    Frame(Device& device,
          const OffscreenTarget& target,
          float backingScaleToUse = 1.f);

    ~Frame();

    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;

    // Begin and end with no pass open. `target` and `timingLabel` must outlive it.
    class Redirect
    {
    public:
        Redirect(Frame& frameToUse,
                 const Texture& target,
                 float backingScaleToUse,
                 std::string_view timingLabel = {});
        ~Redirect();

        Redirect(const Redirect&) = delete;
        Redirect& operator=(const Redirect&) = delete;

    private:
        Frame& frame;
        const Texture* previousTarget;
        float previousScale;
        std::string_view previousTimingLabel;
    };

    // Begin and end with no pass open. Buffer updates and command buffers made
    // meanwhile run after what the frame recorded before it and ahead of what the
    // frame records next.
    class Pause
    {
    public:
        explicit Pause(Frame& frameToUse);
        ~Pause();

        Pause(const Pause&) = delete;
        Pause& operator=(const Pause&) = delete;

    private:
        Frame& frame;
    };

    bool isRedirected() const;

    // Derive projections from this, not from a size cached in resized().
    Graphics::Point pixelSize() const;

    float backingScale() const;
    Graphics::Point logicalSize() const;

    RenderPass beginPass(const RenderPassDescriptor& descriptor = {});

    // `target` needs TextureDescriptor::renderTarget, else the pass records
    // nothing.
    RenderPass beginPass(const Texture& target,
                         const RenderPassDescriptor& descriptor = {});

    // The descriptor's clearColor and clear are not read.
    RenderPass beginMultiTargetPass(std::span<const ColorTarget> targets,
                                    const RenderPassDescriptor& descriptor = {});

    RenderPass beginMultiTargetPass(std::span<const Texture* const> targets,
                                    const RenderPassDescriptor& descriptor = {});

    // End the returned pass before beginning the next one.
    ComputePass beginCompute(std::string_view label = {},
                             DispatchOrder order = DispatchOrder::Serial);

    // No pass may be open. Afterwards, reads see what the frame drew so far.
    void flush();

    // No pass may be open. A copy that does not fit is traced and dropped.
    void copy(const Texture& source, const Texture& destination);
    void copy(const Texture& source,
              const Texture& destination,
              const TextureCopyRegion& region);

    // Offsets and length are multiples of four.
    void copy(const Buffer& source, const Buffer& destination);
    void copy(const Buffer& source,
              const Buffer& destination,
              std::int64_t sourceOffset,
              std::int64_t destinationOffset,
              std::int64_t bytes);

    void copy(const Buffer& source,
              const Texture& destination,
              const BufferTextureCopy& layout = {});
    void copy(const Texture& source,
              const Buffer& destination,
              const BufferTextureCopy& layout = {});

    // No pass may be open.
    void generateMipmaps(const Texture& texture);

    // No pass may be open. Build bottom-level structures before the top level.
    void build(BottomLevelAccelerationStructure& structure);
    void refit(BottomLevelAccelerationStructure& structure);
    void build(TopLevelAccelerationStructure& structure,
               std::span<const AccelerationStructureInstance> instances);
    void refit(TopLevelAccelerationStructure& structure,
               std::span<const AccelerationStructureInstance> instances);

    TextureFormat drawableFormat() const;

    // Call after the last pass into the drawable, with no pass open.
    bool copyDrawable(const Texture& destination);

    bool isValid() const;

private:
    Graphics::Point nativePixelSize() const;
    RenderPass beginNativePass(const RenderPassDescriptor& descriptor);
    TextureFormat nativeDrawableFormat() const;
    bool copyNativeDrawable(const Texture& destination);
    bool isNativeValid() const;

    static bool canRenderInto(std::span<const ColorTarget> targets,
                              const RenderPassDescriptor& descriptor);

    static ColorTarget depthSource(std::span<const ColorTarget> targets,
                                   const RenderPassDescriptor& descriptor);

    static OcclusionQueries*
        occlusionQueriesFor(const RenderPassDescriptor& descriptor);

    bool canCopyDrawableInto(const Texture& destination) const;

    void* nativeRecording() const;

    void recordStructure(BottomLevelAccelerationStructure& structure, bool refit);
    void recordStructure(TopLevelAccelerationStructure& structure,
                         std::span<const AccelerationStructureInstance> instances,
                         bool refit);

    void pauseRecording();
    void resumeRecording();
    friend class Device;
    friend class TemporalUpscalerBackend;

    struct Nesting
    {
        Nesting(Device& device, Frame& frame);
        ~Nesting();

        Nesting(const Nesting&) = delete;
        Nesting& operator=(const Nesting&) = delete;

        Device* device;
        FrameNesting place;
    };

    Nesting nesting;

    struct Native;
    Pimpl<Native> impl;

    float scale = 1.f;
    const Texture* redirectTarget = nullptr;
};
} // namespace eacp::GPU
