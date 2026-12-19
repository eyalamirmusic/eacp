#include "LayerRenderer.h"

#include <eacp/GPU/Codegen/ShaderProgram.h>
#include <eacp/GPUWidgets/View/ClipCoverage.h>

#include <algorithm>

namespace eacp::UI
{
namespace
{
struct LayerVertex
{
    float corner[2];
};

constexpr LayerVertex layerUnitQuad[] = {
    {{0.f, 0.f}},
    {{1.f, 0.f}},
    {{1.f, 1.f}},
    {{0.f, 0.f}},
    {{1.f, 1.f}},
    {{0.f, 1.f}},
};

constexpr auto smallestCoverage = 1.f / 512.f;
} // namespace

struct LayerRenderer::Program final : GPU::ShaderProgram
{
    Program()
    {
        content.sampling = {GPU::TextureFilter::Linear,
                            GPU::TextureAddressMode::Clamp};

        clipAtlas.sampling = {GPU::TextureFilter::Nearest,
                              GPU::TextureAddressMode::Clamp};
        compile();
    }

    void define() override
    {
        auto corner = vertexInput(&LayerVertex::corner);

        auto local =
            float2(corner.x() * destination.z(), corner.y() * destination.w());

        auto placed =
            float2(matrix.x() * local.x() + matrix.z() * local.y() + offset.x(),
                   matrix.y() * local.x() + matrix.w() * local.y() + offset.y());

        auto position =
            float2(destination.x() + placed.x(), destination.y() + placed.y());

        auto clipX = position.x() / screenSize.x() * 2.f - 1.f;
        auto clipY = 1.f - position.y() / screenSize.y() * 2.f;
        setPosition(float4(clipX, clipY, 0.f, 1.f));

        auto fragUV = varying(float2(contentUV.x() + corner.x() * contentUV.z(),
                                     contentUV.y() + corner.y() * contentUV.w()));

        auto fragPosition = varying(position);

        auto sampled = sample(content, fragUV);

        auto coverage = max(sampled.w(), smallestCoverage);
        auto colour = mix(sampled.xyz() / coverage, sampled.xyz(), opaque);

        auto alpha = max(sampled.w(), opaque) * opacity
                     * clip.coverage(fragPosition, clipAtlas);

        setFragment(float4(colour.x(), colour.y(), colour.z(), alpha));
    }

    void reflectMembers(GPU::ShaderVisitor& visitor) override
    {
        EACP_GPU_FIELDS(visitor,
                        screenSize,
                        destination,
                        contentUV,
                        opacity,
                        opaque,
                        matrix,
                        offset)
        clip.reflect(visitor);
        EACP_GPU_FIELDS(visitor, content, clipAtlas)
    }

    GPU::Uniform<GPU::Float2> screenSize;
    GPU::Uniform<GPU::Float4> destination;
    GPU::Uniform<GPU::Float4> contentUV;
    GPU::Uniform<GPU::Float> opacity;
    GPU::Uniform<GPU::Float> opaque;
    GPU::Uniform<GPU::Float4> matrix;
    GPU::Uniform<GPU::Float2> offset;

    GPUWidgets::ClipUniforms clip;
    GPU::Uniform<GPU::Texture2D> content;
    GPU::Uniform<GPU::Texture2D> clipAtlas;
};

LayerRenderer::LayerRenderer(Point logicalSizeToUse,
                             int sampleCountToUse,
                             GPU::PixelFormat colorFormatToUse)
    : logicalSize(logicalSizeToUse)
    , sampleCount(sampleCountToUse)
    , colorFormat(colorFormatToUse)
{
    program.create();
    program->setVertices(layerUnitQuad);
    program->prepare(sampleCount,
                     false,
                     GPU::PrimitiveTopology::Triangles,
                     GPU::BlendMode::AlphaBlendOntoTransparent,
                     colorFormat);
}

LayerRenderer::~LayerRenderer() = default;

void LayerRenderer::setLogicalSize(Point size)
{
    logicalSize = {std::max(1.f, size.x), std::max(1.f, size.y)};
}

void LayerRenderer::setPixelScale(float scale)
{
    pixelScale = scale;
}

void LayerRenderer::draw(GPU::RenderPass& pass,
                         const Layer& layer,
                         const Rect& destination,
                         const ClipMask& clip,
                         const CoverageAtlas& atlas)
{
    if (layer.isEmpty() || destination.w <= 0.f || destination.h <= 0.f
        || layer.getOpacity() <= 0.f)
        return;

    auto uv = layer.getContentUV();
    auto placed = layer.placeOnPixels(destination, pixelScale);

    program->screenSize = Array {logicalSize.x, logicalSize.y};
    program->destination = Array<float, 4> {placed.x, placed.y, placed.w, placed.h};
    program->contentUV = Array<float, 4> {uv.x, uv.y, uv.w, uv.h};
    program->opacity = layer.getOpacity();
    program->opaque = layer.opaque ? 1.f : 0.f;

    const auto& placement = layer.getTransform();

    program->matrix =
        Array<float, 4> {placement.a, placement.b, placement.c, placement.d};

    auto inset = Point {destination.x - placed.x, destination.y - placed.y};
    auto turnedInset = placement.apply(inset);

    program->offset =
        Array {placement.tx + inset.x - (turnedInset.x - placement.tx),
               placement.ty + inset.y - (turnedInset.y - placement.ty)};

    program->clip.set(clip, atlas.getOpaqueUV());
    program->content = layer.getTexture();
    program->clipAtlas = atlas.getTexture();

    pass.draw(*program);
}

void LayerRenderer::forEachShaderGraph(const GPU::ShaderGraphVisitor& visit)
{
    visit(Program {}.graph());
}
} // namespace eacp::UI
