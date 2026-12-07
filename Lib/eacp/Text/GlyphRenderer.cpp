#include "GlyphRenderer.h"
#include "GlyphAtlas.h"

#include <eacp/GPU/Codegen/ShaderProgram.h>
#include <eacp/GPUWidgets/View/ClipCoverage.h>
#include <eacp/GPU/Pipeline/RenderPipeline.h>

// No EACP_SHADER_VALUE declarations here: every field the shader reads is a
// plain float[N], which the EDSL already maps to FloatN. The macro is only
// needed for structs with named components (a Vec2 with .x and .y).

namespace eacp::Text
{
using namespace eacp::GPU;

namespace
{
// A unit-quad corner, each component 0 or 1, mapped onto each glyph's rect.
struct GlyphQuadCorner
{
    float corner[2];
};

constexpr GlyphQuadCorner unitQuad[] = {
    {{0.f, 0.f}},
    {{1.f, 0.f}},
    {{0.f, 1.f}},
    {{1.f, 0.f}},
    {{1.f, 1.f}},
    {{0.f, 1.f}},
};
} // namespace

// One shader body for both atlases, with the coverage handling switched at
// build time: a mask supplies alpha from its single channel, a colour glyph
// carries its own RGBA.
//
// And with the clip switched the same way: a clipped program carries the clip's
// uniforms and the coverage atlas besides, an unclipped one is the program this
// renderer always had, so text that is never clipped pays nothing for it.
struct GlyphRenderer::Program final : ShaderProgram
{
    Program(bool coloredToUse, bool clippedToUse)
        : colored(coloredToUse)
        , clipped(clippedToUse)
    {
        // Linear so a glyph drawn at a fractional position or a non-integer
        // zoom resamples smoothly rather than shimmering. Declared here rather
        // than on the atlas texture because the shader is what decides how it
        // samples - see GPU::TextureSampling.
        atlas.sampling = {TextureFilter::Linear, TextureAddressMode::Clamp};

        // Nearest, as every reader of a coverage atlas samples it: a mask is
        // read at the size it was rasterized.
        clipAtlas.sampling = {TextureFilter::Nearest, TextureAddressMode::Clamp};
        compile();
    }

    void define() override
    {
        auto corner = vertexInput(&GlyphQuadCorner::corner);
        auto rect = instanceInput(&GlyphInstance::rect, 1);
        auto source = instanceInput(&GlyphInstance::source, 1);
        auto color = instanceInput(&GlyphInstance::color, 1);

        // Unit corner -> destination rect, in logical points.
        auto position = float2(rect.x() + corner.x() * rect.z(),
                               rect.y() + corner.y() * rect.w());

        // Points -> clip space. Y is flipped because the geometry is authored
        // y-down, matching Graphics::Rect and every layout calculation above.
        auto clipX = position.x() / screenSize.x() * 2.0f - 1.0f;
        auto clipY = 1.0f - position.y() / screenSize.y() * 2.0f;

        setPosition(float4(clipX, clipY, 0.0f, 1.0f));

        // Texel rect -> normalised UV.
        auto uv = float2((source.x() + corner.x() * source.z()) / atlasSize.x(),
                         (source.y() + corner.y() * source.w()) / atlasSize.y());

        auto sampled = sample(atlas, varying(uv));
        auto tint = varying(color);

        // The colour glyph's alpha or the mask's coverage, before the clip. Only
        // the chosen arm is built: this is C++ choosing which graph to make.
        auto alpha = colored ? sampled.w() * tint.w() : tint.w() * sampled.x();

        if (clipped)
            alpha = alpha * clip.coverage(varying(position), clipAtlas);

        if (colored)
        {
            // A colour glyph carries its own colour; the instance colour only
            // supplies alpha, so a faded emoji is still possible.
            setFragment(float4(sampled.x(), sampled.y(), sampled.z(), alpha));
        }
        else
        {
            // The whole reason this shader exists. An R8Unorm sample arrives as
            // (coverage, 0, 0, 1): the coverage is in red and the alpha is a
            // meaningless 1. Multiplying that by a tint — which is what a
            // general sprite shader does — yields opaque red. Coverage has to
            // become *alpha* instead, leaving the colour untouched.
            setFragment(float4(tint.x(), tint.y(), tint.z(), alpha));
        }
    }

    // By hand rather than EACP_SHADER, because what a program declares depends
    // on whether it is clipped: an unclipped one binds exactly what it always
    // did.
    void reflectMembers(ShaderVisitor& visitor) override
    {
        EACP_GPU_FIELDS(visitor, screenSize, atlasSize)

        if (clipped)
            clip.reflect(visitor);

        EACP_GPU_FIELDS(visitor, atlas)

        if (clipped)
            visitor("clipAtlas", clipAtlas);
    }

    Uniform<Float2> screenSize;
    Uniform<Float2> atlasSize;
    Uniform<Texture2D> atlas;

    GPUWidgets::ClipUniforms clip;
    Uniform<Texture2D> clipAtlas;

    bool colored = false;
    bool clipped = false;
};

GlyphRenderer::GlyphRenderer()
    : maskProgram(makeOwned<Program>(false, false))
    , colorProgram(makeOwned<Program>(true, false))
{
}

GlyphRenderer::~GlyphRenderer() = default;

void GlyphRenderer::setViewportSize(Graphics::Point size)
{
    viewport = {size.x > 0.f ? size.x : 1.f, size.y > 0.f ? size.y : 1.f};
}

void GlyphRenderer::setSampleCount(int count)
{
    count = count > 0 ? count : 1;

    if (count == sampleCount)
        return;

    sampleCount = count;
    prepared = false;
    clippedPrepared = false;
}

void GlyphRenderer::begin()
{
    masks.clear();
    colors.clear();
}

void GlyphRenderer::setClip(const GPUWidgets::CoverageClip& clipToUse,
                            const GPU::Texture& coverageAtlas,
                            const Graphics::Rect& opaqueUV)
{
    clip = clipToUse;
    clipAtlas = &coverageAtlas;
    clipOpaqueUV = opaqueUV;
}

void GlyphRenderer::clearClip()
{
    clip = {};
    clipAtlas = nullptr;
}

bool GlyphRenderer::isClipped() const
{
    return clipAtlas != nullptr && !clip.isEmpty();
}

void GlyphRenderer::add(const Graphics::Rect& destination,
                        const Graphics::Rect& source,
                        const Graphics::Color& color,
                        bool colored)
{
    if (destination.w <= 0.f || destination.h <= 0.f)
        return;

    auto instance = GlyphInstance {};

    instance.rect[0] = destination.x;
    instance.rect[1] = destination.y;
    instance.rect[2] = destination.w;
    instance.rect[3] = destination.h;

    instance.source[0] = source.x;
    instance.source[1] = source.y;
    instance.source[2] = source.w;
    instance.source[3] = source.h;

    instance.color[0] = color.r;
    instance.color[1] = color.g;
    instance.color[2] = color.b;
    instance.color[3] = color.a;

    (colored ? colors : masks).add(instance);
}

void GlyphRenderer::drawQueue(RenderPass& pass,
                              Vector<GlyphInstance>& queue,
                              Texture& texture,
                              bool colored)
{
    if (queue.empty())
        return;

    auto clipped = isClipped();

    if (clipped)
        prepareClipped();

    auto& unclippedProgram = colored ? *colorProgram : *maskProgram;
    auto& program = !clipped  ? unclippedProgram
                    : colored ? *clippedColorProgram
                              : *clippedMaskProgram;

    program.screenSize = Array {viewport.x, viewport.y};
    program.atlasSize = Array {static_cast<float>(texture.width()),
                               static_cast<float>(texture.height())};
    program.atlas = texture;

    if (clipped)
    {
        program.clip.set(clip, clipOpaqueUV);
        program.clipAtlas = *clipAtlas;
    }

    program.setInstances(1, queue.data(), queue.size());

    pass.drawInstanced(program, queue.size());
}

void GlyphRenderer::prepare(Program& program)
{
    // Blending is required: glyph coverage is an alpha ramp, and without it the
    // antialiased edges punch holes in whatever is behind them.
    //
    // The mode that accumulates the destination's alpha rather than weighting
    // the source's by itself, which is what a target something will composite
    // through needs -- a string drawn into a texture, and then that texture
    // faded, otherwise loses the coverage of every edge it has. On a window's
    // own drawable, where the destination is opaque already, the two are the
    // same picture.
    program.prepare(sampleCount,
                    false,
                    PrimitiveTopology::Triangles,
                    BlendMode::AlphaBlendOntoTransparent);

    // The quad every glyph is instanced over never changes, so it is uploaded
    // once here rather than per draw. Per draw it was a buffer built and thrown
    // away for six vertices that were already on the GPU - cheap on Metal, and
    // two committed resources and a queue submission on D3D12.
    program.setVertices(unitQuad);
}

void GlyphRenderer::prepareClipped()
{
    // Built the first time a clip arrives rather than with the renderer, so an
    // interface that never clips its text never compiles them.
    if (clippedMaskProgram == nullptr)
    {
        clippedMaskProgram = makeOwned<Program>(false, true);
        clippedColorProgram = makeOwned<Program>(true, true);
        clippedPrepared = false;
    }

    if (clippedPrepared)
        return;

    prepare(*clippedMaskProgram);
    prepare(*clippedColorProgram);

    clippedPrepared = true;
}

void GlyphRenderer::flush(RenderPass& pass, GlyphAtlas& atlas)
{
    if (!prepared)
    {
        prepare(*maskProgram);
        prepare(*colorProgram);

        prepared = true;
    }

    drawQueue(pass, masks, atlas.maskTexture(), false);
    drawQueue(pass, colors, atlas.colorTexture(), true);

    masks.clear();
    colors.clear();
}

int GlyphRenderer::queuedGlyphs() const
{
    return masks.size() + colors.size();
}

void GlyphRenderer::forEachShaderGraph(const ShaderGraphVisitor& visit)
{
    visit(Program {false, false}.graph());
    visit(Program {true, false}.graph());
    visit(Program {false, true}.graph());
    visit(Program {true, true}.graph());
}
} // namespace eacp::Text
