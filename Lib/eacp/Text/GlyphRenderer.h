#pragma once

#include "Common.h"

#include <eacp/Core/Utils/Containers.h>
#include <eacp/GPUWidgets/View/CoverageClip.h>

namespace eacp::Text
{
class GlyphAtlas;

struct GlyphInstance
{
    // Points: x, y, width, height.
    float rect[4];

    // Atlas texels: x, y, width, height.
    float source[4];

    float color[4];
};

// Draws GlyphAtlas glyphs instanced: at most one draw call per atlas texture.
class GlyphRenderer
{
public:
    GlyphRenderer();
    ~GlyphRenderer();

    GlyphRenderer(const GlyphRenderer&) = delete;
    GlyphRenderer& operator=(const GlyphRenderer&) = delete;

    // In points; cheap to call every frame.
    void setViewportSize(Graphics::Point size);

    // Must match the sample count of the pass flush() draws into.
    void setSampleCount(int count);

    void begin();

    // Multiplies the glyphs of the next flush by a clip whose regions are in
    // the glyphs' points. Change it between flushes; an empty clip is none.
    void setClip(const GPUWidgets::CoverageClip& clip,
                 const GPU::Texture& coverageAtlas,
                 const Graphics::Rect& opaqueUV);

    void clearClip();

    // A mask glyph is tinted by color; a colored glyph is drawn as it is.
    void add(const Graphics::Rect& destination,
             const Graphics::Rect& source,
             const Graphics::Color& color,
             bool colored);

    void flush(GPU::RenderPass& pass, GlyphAtlas& atlas);

    int queuedGlyphs() const;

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
