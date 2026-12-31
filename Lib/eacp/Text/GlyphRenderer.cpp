#include "GlyphRenderer.h"
#include "GlyphAtlas.h"

#include <eacp/GPU/Codegen/ShaderProgram.h>
#include <eacp/GPUWidgets/View/ClipCoverage.h>
#include <eacp/GPU/Pipeline/RenderPipeline.h>

namespace eacp::Text
{
using namespace eacp::GPU;

namespace
{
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

struct GlyphRenderer::Program final : ShaderProgram
{
    Program(bool coloredToUse, bool clippedToUse)
        : colored(coloredToUse)
        , clipped(clippedToUse)
    {
        atlas.sampling = {TextureFilter::Linear, TextureAddressMode::Clamp};
        clipAtlas.sampling = {TextureFilter::Nearest, TextureAddressMode::Clamp};
        compile();
    }

    void define() override
    {
        auto corner = vertexInput(&GlyphQuadCorner::corner);
        auto rect = instanceInput(&GlyphInstance::rect, 1);
        auto source = instanceInput(&GlyphInstance::source, 1);
        auto color = instanceInput(&GlyphInstance::color, 1);

        auto position = float2(rect.x() + corner.x() * rect.z(),
                               rect.y() + corner.y() * rect.w());

        auto clipX = position.x() / screenSize.x() * 2.0f - 1.0f;
        auto clipY = 1.0f - position.y() / screenSize.y() * 2.0f;

        setPosition(float4(clipX, clipY, 0.0f, 1.0f));

        auto uv = float2((source.x() + corner.x() * source.z()) / atlasSize.x(),
                         (source.y() + corner.y() * source.w()) / atlasSize.y());

        auto sampled = sample(atlas, varying(uv));
        auto tint = varying(color);

        auto alpha = colored ? sampled.w() * tint.w() : tint.w() * sampled.x();

        if (clipped)
            alpha = alpha * clip.coverage(varying(position), clipAtlas);

        if (colored)
            setFragment(float4(sampled.x(), sampled.y(), sampled.z(), alpha));
        else
            setFragment(float4(tint.x(), tint.y(), tint.z(), alpha));
    }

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
    program.prepare(sampleCount,
                    false,
                    PrimitiveTopology::Triangles,
                    BlendMode::AlphaBlendOntoTransparent);

    program.setVertices(unitQuad);
}

void GlyphRenderer::prepareClipped()
{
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

    if (!masks.empty())
        drawQueue(pass, masks, atlas.maskTexture(), false);

    if (!colors.empty())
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
