#pragma once

#include "../Common.h"
#include "ClipMask.h"
#include "CoverageAtlas.h"
#include "Gradient.h"

#include <eacp/GPU/Codegen/Forward.h>
#include <eacp/GPU/Frame/RenderPass.h>
#include <eacp/GPU/Pipeline/RenderPipeline.h>
#include <eacp/GPUWidgets/Path/PathTessellator.h>

namespace eacp::UI
{
class GradientRamps;

struct MeshTriangle
{
    float positionA[2];
    float positionB[2];
    float positionC[2];

    // Per corner; the fourth is the gradient kind.
    float coverage[4];

    float color[4];

    // As packGradient writes them.
    float gradient[4];
    float gradientRamp[4];
};

// Draws tessellated filled shapes as instanced triangles, for shapes too large
// for the coverage atlas. Queues go out in flush order: flush ShapeBatch before
// issuing into this one, and the reverse. Whatever is queued is drawn when the
// pass ends.
class MeshBatch : public GPU::RenderPass::Participant
{
public:
    // `logicalSizeToUse` in points. `atlasToUse` is the one the clip is read
    // from.
    MeshBatch(const CoverageAtlas& atlasToUse,
              GradientRamps& rampsToUse,
              Point logicalSizeToUse,
              int sampleCountToUse,
              GPU::PixelFormat colorFormatToUse = GPU::PixelFormat::BGRA8Unorm);

    ~MeshBatch() override;

    void begin(GPU::RenderPass& passToUse);
    void end();
    void flush();

    void setLogicalSize(Point size);

    // Flushes first. Applies to what is queued after the call.
    void setClipMask(const ClipMask& mask);

    // `mesh` is a flat triangle list in a component's points; `offset` places
    // it in the batch's space.
    void addMesh(const Vector<GPUWidgets::MeshVertex>& mesh,
                 Point offset,
                 const Color& color,
                 const GradientFill& gradient = {});

    bool isEmpty() const;

    static void forEachShaderGraph(const GPU::ShaderGraphVisitor& visit);

private:
    struct Program;

    void flushInto(GPU::RenderPass& endingPass) override;
    void detach();

    const CoverageAtlas& atlas;
    GradientRamps& ramps;

    ClipMask clip;

    Point logicalSize;
    int sampleCount = 1;
    GPU::PixelFormat colorFormat = GPU::PixelFormat::BGRA8Unorm;

    OwningPointer<Program> program;
    Vector<MeshTriangle> triangles;

    GPU::RenderPass* pass = nullptr;
};
} // namespace eacp::UI
