#pragma once

#include "../Common.h"
#include "ClipMask.h"
#include "CoverageAtlas.h"

#include <eacp/GPU/Codegen/Forward.h>
#include <eacp/GPU/Frame/RenderPass.h>
#include <eacp/GPU/Pipeline/RenderPipeline.h>

namespace eacp::UI
{
struct ImageInstance
{
    // In points: where the sampled rect's top-left lands, and its two axes.
    float origin[2];
    float edgeX[2];
    float edgeY[2];

    // Normalised.
    float uv0[2];
    float uv1[2];

    float tint[4];

    // Pulls the tinted colour towards it by its own alpha; the alpha is kept.
    float mix[4];

    // In points; radii clockwise from the top-left.
    float cutCentre[2];
    float cutHalfSize[2];
    float cutRadii[4];
};

// Draws images as textured quads, one instanced draw per run of one texture.
// Queues from several batches go out in flush order: flush the others before
// issuing into this one.
class ImageBatch : public GPU::RenderPass::Participant
{
public:
    ImageBatch(const CoverageAtlas& atlasToUse,
               Point logicalSizeToUse,
               int sampleCountToUse,
               GPU::PixelFormat colorFormatToUse = GPU::PixelFormat::BGRA8Unorm);

    ~ImageBatch() override;

    void begin(GPU::RenderPass& passToUse);
    void end();
    void flush();

    bool isEmpty() const;

    // Since begin().
    int getDrawCount() const;

    void setLogicalSize(Point size);

    // Device pixels per point.
    void setPixelScale(float scale);

    // Flushes first. In render-target pixels.
    void setScissorRect(const Rect& rectInPixels);
    void clearScissorRect();

    // Flushes first. Applies to what is queued after the call.
    void setClipMask(const ClipMask& mask);

    // `uv` normalised; `mix` as in ImageStyle. Not retained: `texture` must
    // outlive the flush.
    void draw(const GPU::Texture& texture,
              const Rect& destination,
              const Rect& uv,
              const Color& tint,
              const RoundedRect& corners = {},
              const Color& mix = Color::transparent());

    static void forEachShaderGraph(const GPU::ShaderGraphVisitor& visit);

private:
    struct Program;

    void flushInto(GPU::RenderPass& endingPass) override;
    void detach();

    const CoverageAtlas& atlas;

    ClipMask clip;

    Point logicalSize;
    float pixelScale = 1.f;
    int sampleCount = 1;
    GPU::PixelFormat colorFormat = GPU::PixelFormat::BGRA8Unorm;

    OwningPointer<Program> program;

    Vector<ImageInstance> instances;
    const GPU::Texture* batchTexture = nullptr;

    int draws = 0;

    GPU::RenderPass* pass = nullptr;
};
} // namespace eacp::UI
