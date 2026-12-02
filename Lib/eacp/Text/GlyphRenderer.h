#pragma once

#include "Common.h"

#include <eacp/Core/Utils/Containers.h>
#include <eacp/GPUWidgets/View/ClipCoverage.h>

namespace eacp::Text
{
class GlyphAtlas;

// One glyph to draw. Everything varying per glyph lives here so a whole screen
// of text is a single draw call.
struct GlyphInstance
{
    // Destination rect in logical points: x, y, width, height.
    float rect[4];

    // Source rect in atlas texels: x, y, width, height.
    float source[4];

    float color[4];
};

// Draws glyphs from a GlyphAtlas, batched and instanced.
//
// Lives here rather than in each app because without it a GlyphAtlas cannot
// actually be drawn: two reasons, and both would otherwise be reimplemented
// identically by every consumer.
//
//  1. **Correctness.** The mask atlas is R8Unorm, which samples as
//     (coverage, 0, 0, 1) — the coverage is in red and the alpha is a
//     meaningless 1. Sprites::SpriteRenderer multiplies the sample by its tint,
//     so a mask drawn through it comes out opaque red rather than tinted text.
//     A glyph shader has to move coverage into the *alpha* channel instead:
//     `float4(colour.rgb, colour.a * coverage)`.
//
//  2. **Cost.** SpriteRenderer issues one draw call per quad, with a fresh
//     uniform upload and texture bind each time. A screenful of code is
//     thousands of glyphs; here it is one drawInstanced.
class GlyphRenderer
{
public:
    GlyphRenderer();

    // Defined in the .cpp, where Program is complete. Without it the implicit
    // destructor would delete an incomplete type here in the header, which is
    // undefined behaviour rather than merely a warning.
    ~GlyphRenderer();

    GlyphRenderer(const GlyphRenderer&) = delete;
    GlyphRenderer& operator=(const GlyphRenderer&) = delete;

    // Logical size of the surface being drawn into, for the pixel-to-clip
    // mapping. Cheap to call every frame — unlike SpriteRenderer, whose logical
    // size is baked at construction and forces a rebuild on every resize.
    void setViewportSize(Graphics::Point size);

    // The pipelines are built for it: a multisampled pass rejects a
    // single-sample pipeline.
    void setSampleCount(int count);

    void begin();

    // Multiplies every glyph the next flush draws by a clip: its masks are rects
    // of `coverageAtlas`, and `opaqueUV` the texel of it that multiplies by one,
    // standing in for an unused mask. The clip's regions are in the same points
    // the glyphs are placed in. It is state, so a change of it belongs between
    // flushes, the way a scissor change does.
    //
    // An empty clip is none, and draws through the programs an unclipped
    // renderer always has -- the clipped pair is built the first time a clip
    // arrives -- so text that is never clipped costs exactly what it did.
    void setClip(const GPUWidgets::CoverageClip& clip,
                 const GPU::Texture& coverageAtlas,
                 const Graphics::Rect& opaqueUV);

    void clearClip();

    // Queues one glyph. Mask and colour glyphs go to separate queues because
    // they sample different textures and shade differently: a mask is tinted,
    // a colour glyph carries its own colour and is drawn as-is.
    void add(const Graphics::Rect& destination,
             const Graphics::Rect& source,
             const Graphics::Color& color,
             bool colored);

    // Submits the queued glyphs: at most two draw calls, one per atlas, under
    // the clip in force.
    void flush(GPU::RenderPass& pass, GlyphAtlas& atlas);

    int queuedGlyphs() const;

    // The shaders this renderer builds -- mask and colour, each unclipped and
    // clipped -- handed over as graphs so a test can emit them in a dialect this
    // platform does not itself compile.
    static void forEachShaderGraph(const GPU::ShaderGraphVisitor& visit);

private:
    struct Program;

    void drawQueue(GPU::RenderPass& pass,
                   Vector<GlyphInstance>& queue,
                   GPU::Texture& texture,
                   bool colored);

    void prepare(Program& program);
    void prepareClipped();

    bool isClipped() const;

    OwningPointer<Program> maskProgram;
    OwningPointer<Program> colorProgram;
    OwningPointer<Program> clippedMaskProgram;
    OwningPointer<Program> clippedColorProgram;

    Vector<GlyphInstance> masks;
    Vector<GlyphInstance> colors;

    GPUWidgets::CoverageClip clip;
    const GPU::Texture* clipAtlas = nullptr;
    Graphics::Rect clipOpaqueUV;

    Graphics::Point viewport {1.f, 1.f};
    int sampleCount = 1;
    bool prepared = false;
    bool clippedPrepared = false;
};
} // namespace eacp::Text
