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

// Below this a pixel of the layer held no coverage at all, so there is no colour
// in it to divide back out and any answer is as good as any other. Above it the
// division is exact.
constexpr auto smallestCoverage = 1.f / 512.f;
} // namespace

struct LayerRenderer::Program final : GPU::ShaderProgram
{
    Program()
    {
        // Linear, unlike the coverage atlas beside it, for a layer that is
        // turned or scaled. An untransformed one is placed texel to pixel on
        // whole pixels -- see Layer::placeOnPixels -- so every fragment samples
        // a texel's centre and the filter changes nothing.
        content.sampling = {GPU::TextureFilter::Linear,
                            GPU::TextureAddressMode::Clamp};

        clipAtlas.sampling = {GPU::TextureFilter::Nearest,
                              GPU::TextureAddressMode::Clamp};
        compile();
    }

    void define() override
    {
        auto corner = vertexInput(&LayerVertex::corner);

        // The corner in the layer's own space, then through the matrix, then
        // where the layer sits: which is what makes the transform local, so a
        // layer turned about its middle stays turned about its middle wherever
        // it is composited -- including into another layer's texture.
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

        // The colour, weighted by the coverage the layer pass left in the alpha
        // channel. Divided out here and multiplied back by the blend, which is
        // exact wherever there is any coverage to divide by.
        //
        // An opaque layer is a solid rectangle whatever its alpha says, as a
        // GPUView is: its colour is taken as it stands, at full coverage.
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

    // 1 for a layer whose alpha is ignored, 0 for one composited by it.
    GPU::Uniform<GPU::Float> opaque;

    // The layer's transform, as SVG writes it: (a, b, c, d) and (tx, ty).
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

    // The same blend every renderer in this tier uses, so that a layer drawn
    // into another layer accumulates coverage as correctly as one drawn onto the
    // window.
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

    // The matrix is about the bounds' own corner, which is `inset` into the
    // quad rather than at its corner -- so the quad is turned about that point:
    // moved to it, turned, and moved back.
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
