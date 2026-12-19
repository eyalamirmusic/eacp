#pragma once

#include "../Common.h"
#include "ClipMask.h"
#include "CoverageAtlas.h"
#include "Gradient.h"
#include "ShapeBuilder.h"

#include <eacp/GPU/Codegen/Forward.h>
#include <eacp/GPU/Frame/RenderPass.h>
#include <eacp/GPU/Pipeline/RenderPipeline.h>
#include <eacp/GPUWidgets/Path/AffineTransform.h>

#include <concepts>
#include <cstdint>
#include <optional>

namespace eacp::UI
{
class GradientRamps;
struct ShadowShape;

// `id` is unique among the blocks of one retain scope. With no version the
// block's draw code runs every frame and only changed shapes are uploaded.
struct DrawKey
{
    std::uint64_t id = 0;
    std::optional<std::uint64_t> version;
};

// Counts since the last begin().
struct RetainStats
{
    int visited = 0;
    int recorded = 0;
    int instancesChanged = 0;
    int instancesUploaded = 0;
    int transformsChanged = 0;
    int retainedDraws = 0;
    int immediateDraws = 0;
    int freed = 0;
};

// Draws what is still queued when the pass passed to begin() ends.
class ShapeBatch : public GPU::RenderPass::Participant
{
public:
    using AffineTransform = GPUWidgets::AffineTransform;

    // True when the block's draw code must run; shapes drawn while it lives
    // are recorded into the block.
    class [[nodiscard]] RetainScope
    {
    public:
        ~RetainScope();

        RetainScope(const RetainScope&) = delete;
        RetainScope& operator=(const RetainScope&) = delete;

        explicit operator bool() const { return recording; }

    private:
        friend class ShapeBatch;

        RetainScope(ShapeBatch& batchToUse, bool isRecording);

        ShapeBatch& batch;
        bool recording = false;
    };

    // The atlas and ramps must outlive the batch. pixelScale is device pixels
    // per point.
    ShapeBatch(const CoverageAtlas& atlasToUse,
               GradientRamps& rampsToUse,
               Point logicalSizeToUse,
               float pixelScaleToUse,
               int sampleCountToUse,
               GPU::PixelFormat colorFormatToUse = GPU::PixelFormat::BGRA8Unorm);

    ~ShapeBatch() override;

    void begin(GPU::RenderPass& passToUse);

    // `view` applies to every shape drawn until setViewTransform() or end().
    void begin(GPU::RenderPass& passToUse, const AffineTransform& view);

    // Frees every retained block not reached since begin().
    void end();
    void flush();

    // Draws what is queued first.
    void setViewTransform(const AffineTransform& view);

    // Keeps the shapes drawn while the scope is true on the GPU, drawn here in
    // paint order and placed by `transform` (relative to an enclosing block).
    RetainScope retain(const DrawKey& key, const AffineTransform& transform = {});

    // Keyed by its order among the unkeyed blocks of its scope; never versioned.
    RetainScope retain();

    template <std::same_as<AffineTransform> Transform>
    RetainScope retain(const Transform& transform)
    {
        return retainUnkeyed(transform);
    }

    // Makes every retained block record again the next time it is reached.
    void invalidateAll();

    const RetainStats& getRetainStats() const;
    int getRetainedCount() const;

    bool isEmpty() const;
    const CoverageAtlas& getAtlas() const;

    void setLogicalSize(Point size);
    void setPixelScale(float scale);

    // Draws what is queued first.
    void setScissorRect(const Rect& rectInPixels);
    void clearScissorRect();

    // Draws what is queued first. The mask is in the batch's own space.
    void setClipMask(const ClipMask& mask);

    // In view points per axis; reset to 0 by begin(). A retained block keeps
    // the value it was recorded with, so changing it needs a new version.
    void setMinimumSize(float pointsOnScreen);
    float getMinimumSize() const;

    // `color` is used where there is no gradient or the ramps are full.
    void fillRect(const Rect& rect,
                  const Color& color,
                  float cornerRadius = 0.f,
                  const GradientFill& gradient = {});

    void fillRect(const Rect& rect,
                  const Color& color,
                  const CornerRadii& radii,
                  const GradientFill& gradient = {});

    // An outline drawn inside the rect's edges.
    void drawRect(const Rect& rect,
                  const Color& color,
                  float thickness = 1.f,
                  float cornerRadius = 0.f,
                  const GradientFill& gradient = {});

    // Inner corners follow CSS borders.
    void drawRect(const Rect& rect,
                  const Color& color,
                  const BorderWidths& widths,
                  const CornerRadii& radii = {},
                  const GradientFill& gradient = {});

    // Round caps.
    void drawLine(Point a,
                  Point b,
                  const Color& color,
                  float thickness = 1.f,
                  const GradientFill& gradient = {});

    void fillShadow(const ShadowShape& shadow,
                    const Color& color,
                    const GradientFill& gradient = {});

    // `maskUV` is a rect of the batch's atlas. A retained block that draws one
    // records again whenever the atlas's generation changes.
    void fillMask(const Rect& rect,
                  const Color& color,
                  const Rect& maskUV,
                  const GradientFill& gradient = {});

    static void forEachShaderGraph(const GPU::ShaderGraphVisitor& visit);

private:
    struct Program;
    struct Retained;

    void flushInto(GPU::RenderPass& endingPass) override;
    void detach();

    ShapeBuilder builder();

    void flushImmediate();
    void flushRetained();

    RetainScope retainUnkeyed(const AffineTransform& transform);
    RetainScope
        open(const DrawKey& key, bool automatic, const AffineTransform& transform);
    void closeRecording();

    const CoverageAtlas& atlas;
    GradientRamps& ramps;

    ClipMask clip;

    Point logicalSize;
    float pixelScale = 1.f;
    float minimumSize = 0.f;
    int sampleCount = 1;
    GPU::PixelFormat colorFormat = GPU::PixelFormat::BGRA8Unorm;
    AffineTransform viewTransform;

    OwningPointer<Program> program;
    Vector<ShapeInstance> instances;
    OwningPointer<Retained> retained;

    GPU::RenderPass* pass = nullptr;
};
} // namespace eacp::UI
