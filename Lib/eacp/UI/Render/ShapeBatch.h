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

// What a retained block of shapes is known by from one frame to the next: an
// id the caller chooses, unique among the blocks of the scope it is drawn in,
// and the version of what it draws. A block whose id and version both match
// the last frame's is not drawn again at all; one with no version is drawn
// every frame, and its shapes are compared with what the GPU already holds, so
// only what changed is uploaded. See ShapeBatch::retain.
struct DrawKey
{
    std::uint64_t id = 0;
    std::optional<std::uint64_t> version;
};

// What retaining did on the frame since begin(): how many blocks were reached,
// how many had their draw code run, and what reached the GPU.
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

// Draws rounded rectangles, borders and lines, batched and instanced.
//
// One primitive covers all of them, because to a signed distance field they are
// the same shape read three ways: a rounded box, the same box's outline, and a
// box whose corner radius is half its thickness. That matters more than the
// tidiness -- it means a fill, an outline and a line all share one pipeline, so
// a widget that draws all three does not break the batch between them.
//
// Antialiasing is analytic: the fragment's distance from the shape's edge
// becomes its coverage, so a corner is smooth at any radius and any scale
// without multisampling. Which is the point -- the pass cannot use MSAA (the
// glyph pipeline is single-sample, and a multisampled scissor edge feathers),
// so the shapes have to bring their own.
//
// Batching works the way SpriteRenderer's does, and deliberately: begin(pass)
// joins the pass as a Participant, so whatever is still queued is drawn when the
// pass ends and there is no flush call to forget.
//
// Shapes are drawn immediately -- queued this frame, streamed, gone -- unless
// they are drawn inside a retain() scope, which keeps them on the GPU from one
// frame to the next. See retain().
class ShapeBatch : public GPU::RenderPass::Participant
{
public:
    using AffineTransform = GPUWidgets::AffineTransform;

    // What retain() hands back: true when the block's draw code has to run, in
    // which case every shape drawn through the batch until it is destroyed is
    // recorded into the block rather than drawn this frame alone.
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

    // atlas is the coverage texture every shape samples -- a path for its own
    // mask, everything else for the opaque texel that multiplies by one. Taken
    // by reference rather than settable, because the fragment stage always
    // reads it: a batch without one could not draw at all, so there is no
    // useful state in which it is absent.
    //
    // logicalSize is the space draws are expressed in; pixelScale is device
    // pixels per point, which sets how wide the antialiasing ramp is. Both are
    // uniforms, so a resize sets them rather than rebuilding anything.
    ShapeBatch(const CoverageAtlas& atlasToUse,
               GradientRamps& rampsToUse,
               Point logicalSizeToUse,
               float pixelScaleToUse,
               int sampleCountToUse,
               GPU::PixelFormat colorFormatToUse = GPU::PixelFormat::BGRA8Unorm);

    ~ShapeBatch() override;

    void begin(GPU::RenderPass& passToUse);

    // The same, with every shape drawn through `view` after its own placement:
    // a pan and zoom over the whole scene, which costs one uniform rather than
    // touching any shape.
    void begin(GPU::RenderPass& passToUse, const AffineTransform& view);

    // Ends the frame: draws what is queued, and frees every retained block that
    // was not reached since begin().
    void end();
    void flush();

    // Changes the view transform for what is drawn from here on, drawing what
    // is queued first. An overlay in window space after a zoomed scene is a
    // call to this with the identity.
    void setViewTransform(const AffineTransform& view);

    // A block of shapes kept on the GPU from one frame to the next:
    //
    //     batch.begin(pass, view);
    //     drawGrid(batch);                                   // immediate
    //
    //     for (auto& e: objects)
    //         if (auto scope = batch.retain({e.id, e.stamp}, e.transform))
    //             e.draw(batch);                             // recorded
    //
    //     drawSelection(batch);                              // immediate
    //     batch.end();
    //
    // The block is drawn where retain() is called, in paint order with the
    // immediate shapes around it. Its draw code runs -- the scope is true --
    // when the key is new, its version changed, it has no version, or the
    // batch was invalidated since it was recorded; otherwise the shapes the GPU
    // already holds are drawn again, and nothing is recorded or uploaded.
    //
    // The transform places the block: its shapes are drawn in its own space
    // and moved by this on the GPU, so a block that only moves is never drawn
    // again. A block retained inside another one is placed relative to it and
    // is kept and moved with it.
    //
    // A block not reached by end() is freed. Clip and scissor are the batch's
    // at the moment the block is drawn, as they are for an immediate shape.
    RetainScope retain(const DrawKey& key, const AffineTransform& transform = {});

    // A block with no key of its own: its id is its place among the unkeyed
    // blocks of the scope it is drawn in, and it has no version, so its draw
    // code always runs and only what changed is uploaded. Keyed blocks with a
    // version skip the draw code as well; that is the difference.
    RetainScope retain();

    template <std::same_as<AffineTransform> Transform>
    RetainScope retain(const Transform& transform)
    {
        return retainUnkeyed(transform);
    }

    // Makes every retained block record again the next time it is reached,
    // for when what its draw code would produce has changed under it -- code
    // that was hot reloaded, say.
    void invalidateAll();

    const RetainStats& getRetainStats() const;
    int getRetainedCount() const;

    // Whether a flush would draw anything, which is what a caller ordering this
    // renderer against another one has to know: see MeshBatch.
    bool isEmpty() const;

    // The texture every shape's coverage lives in, which a caller drawing
    // something else under the same clip needs: a clip is a rect of this atlas
    // however the thing it cuts was drawn. See LayerRenderer.
    const CoverageAtlas& getAtlas() const;

    void setLogicalSize(Point size);
    void setPixelScale(float scale);

    // Draws what is queued and then clips the pass, so that what was issued
    // before the call escapes the new clip. Render-target *pixels*, matching
    // RenderPass::setScissorRect.
    void setScissorRect(const Rect& rectInPixels);
    void clearScissorRect();

    // Multiplies everything queued after the call by a second mask out of the
    // same atlas, in the batch's own space. Draws what is queued first, for the
    // reason the scissor does: the clip is one uniform for the whole draw, so a
    // change of it is a batch break. An empty mask is no clip at all.
    void setClipMask(const ClipMask& mask);

    // The smallest every rect, outline and line drawn from here on shows on
    // the screen, in view points along each of its own axes, so a tiny object
    // stays visible at a far zoom: see ShapeBuilder::setMinimumSize. Held in
    // each shape, so it costs no batch break, and a retained block keeps the
    // value it was recorded with -- a block that changes it bumps its version.
    // Back to 0, true size, at every begin().
    void setMinimumSize(float pointsOnScreen);
    float getMinimumSize() const;

    // Every call below takes the fill twice over: a colour, and a gradient that
    // replaces it where there is one. Both rather than one of the two, because
    // a gradient the ramps had no room for falls back to the colour beside it --
    // so a shape always has something to be drawn in. See ShapeBuilder, which
    // turns each into instances.
    void fillRect(const Rect& rect,
                  const Color& color,
                  float cornerRadius = 0.f,
                  const GradientFill& gradient = {});

    // The same with a radius per corner, fitted to the rect as fittedRadii
    // fits them.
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

    // The same with a width per side and a radius per corner: the box less
    // the box inset by the widths, each inner corner an ellipse of the outer
    // radius less the side across each axis -- a circle where the two sides
    // meeting there agree, as CSS draws it. A side of zero is undrawn, and
    // widths that meet across the box leave nothing to inset, so the outline
    // fills it.
    void drawRect(const Rect& rect,
                  const Color& color,
                  const BorderWidths& widths,
                  const CornerRadii& radii = {},
                  const GradientFill& gradient = {});

    // A line of any orientation, with round caps -- which the distance field
    // gives for nothing, the cap being the corner radius of a box one thickness
    // tall.
    void drawLine(Point a,
                  Point b,
                  const Color& color,
                  float thickness = 1.f,
                  const GradientFill& gradient = {});

    // A disc, and a ring drawn inside the same circle: the rounded box whose
    // corner radius is half its side, around `centre`.
    void fillCircle(Point centre,
                    float radius,
                    const Color& color,
                    const GradientFill& gradient = {});

    void drawCircle(Point centre,
                    float radius,
                    const Color& color,
                    float thickness = 1.f,
                    const GradientFill& gradient = {});

    // The shadow a box casts: the same rounded-box field, read through a ramp
    // as wide as the blur rather than as wide as a pixel, and cut back out of
    // the box itself -- outside it for an outer shadow, inside it for an inset
    // one.
    //
    // The ramp is a smoothstep across twice the blur, which is the cheapest
    // curve that reads as a Gaussian of half the radius -- the blur CSS asks
    // for -- and costs the field it already computes plus a few instructions.
    void fillShadow(const ShadowShape& shadow,
                    const Color& color,
                    const GradientFill& gradient = {});

    // A rect painted through a coverage mask: the atlas rect `maskUV` decides
    // how much of `color` each pixel gets. This is how a vector path draws, and
    // it joins the same batch as everything above it -- which is the whole
    // reason the mask lives in a shared atlas rather than a texture of its own.
    //
    // The rect is the mask's own footprint and takes no antialiasing margin: the
    // mask already carries its own soft edge, and the box around it is square.
    //
    // A retained block that draws one records again whenever the atlas's
    // generation changes, since that moves every uv it holds.
    void fillMask(const Rect& rect,
                  const Color& color,
                  const Rect& maskUV,
                  const GradientFill& gradient = {});

    // The shaders this batch builds -- the immediate one and the retained one
    // -- handed over as graphs so a test can emit them in a dialect this
    // platform does not itself compile.
    static void forEachShaderGraph(const GPU::ShaderGraphVisitor& visit);

private:
    struct Program;
    struct Retained;

    void flushInto(GPU::RenderPass& endingPass) override;
    void detach();

    // Where a shape drawn now goes: the open recording's list, or the frame's,
    // having drawn the retained blocks queued before it so paint order holds.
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
