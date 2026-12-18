#include "SpriteRenderer.h"
#include "SpriteShaders.h"

#include <eacp/GPU/Device/Device.h>

#include <optional>

namespace eacp::Sprites
{
struct SpriteRenderer::Programs
{
    Array<std::optional<SpriteShader>, GPU::samplingConfigurations> sprite;
    Array<std::optional<Nv12Shader>, GPU::samplingConfigurations> nv12;
};

namespace
{
constexpr SpriteVertex unitQuad[] = {
    {{0.0f, 0.0f}},
    {{1.0f, 0.0f}},
    {{1.0f, 1.0f}},
    {{0.0f, 0.0f}},
    {{1.0f, 1.0f}},
    {{0.0f, 1.0f}},
};

constexpr unsigned char whitePixel[] = {255, 255, 255, 255};

template <typename Program>
void prepareBlended(Program& program, int sampleCount, GPU::PixelFormat colorFormat)
{
    program.setVertices(unitQuad);
    program.prepare(sampleCount,
                    false,
                    GPU::PrimitiveTopology::Triangles,
                    GPU::BlendMode::AlphaBlend,
                    colorFormat);
}

GPU::Texture makeWhiteTexture()
{
    auto descriptor = GPU::TextureDescriptor {};
    descriptor.width = 1;
    descriptor.height = 1;
    descriptor.format = GPU::TextureFormat::RGBA8Unorm;

    return GPU::Device::shared().makeTexture(descriptor, whitePixel);
}

// The shader divides by this, and a view is zero-sized before its first layout.
Point usableSize(Point size)
{
    return {size.x > 0.0f ? size.x : 1.0f, size.y > 0.0f ? size.y : 1.0f};
}
} // namespace

SpriteRenderer::SpriteRenderer(Point logicalSizeToUse,
                               int sampleCountToUse,
                               GPU::PixelFormat colorFormatToUse)
    : logicalSize(usableSize(logicalSizeToUse))
    , sampleCount(sampleCountToUse)
    , colorFormat(colorFormatToUse)
    , white(makeWhiteTexture())
{
}

SpriteShader& SpriteRenderer::programFor(GPU::TextureSampling sampling)
{
    auto& slot = programs->sprite[GPU::samplingIndex(sampling)];

    if (!slot.has_value())
        prepareBlended(slot.emplace(sampling), sampleCount, colorFormat);

    return *slot;
}

Nv12Shader& SpriteRenderer::nv12ProgramFor(GPU::TextureSampling sampling)
{
    auto& slot = programs->nv12[GPU::samplingIndex(sampling)];

    if (!slot.has_value())
        prepareBlended(slot.emplace(sampling), sampleCount, colorFormat);

    return *slot;
}

SpriteRenderer::~SpriteRenderer()
{
    // Destroying mid-pass is already a bug; still don't leave the pass dangling.
    detach();
}

void SpriteRenderer::begin(GPU::RenderPass& passToUse)
{
    detach();

    instances.clear();
    batchTexture = nullptr;

    pass = &passToUse;
    passToUse.addParticipant(*this);
}

void SpriteRenderer::end()
{
    flush();
    detach();
}

void SpriteRenderer::flushInto(GPU::RenderPass&)
{
    flush();

    // Not detach(): the pass is iterating its participant list right now.
    pass = nullptr;
}

void SpriteRenderer::detach()
{
    if (pass == nullptr)
        return;

    pass->removeParticipant(*this);
    pass = nullptr;
}

void SpriteRenderer::ensure(Point logicalSizeToUse, int sampleCountToUse)
{
    setLogicalSize(logicalSizeToUse);

    if (sampleCountToUse == sampleCount)
        return;

    flush();
    sampleCount = sampleCountToUse;
    programs = Pimpl<Programs> {};
}

Point SpriteRenderer::getLogicalSize() const
{
    return logicalSize;
}

void SpriteRenderer::setLogicalSize(Point size)
{
    const auto usable = usableSize(size);

    if (usable.x == logicalSize.x && usable.y == logicalSize.y)
        return;

    // The queued quads were issued in the old space.
    flush();
    logicalSize = usable;
}

void SpriteRenderer::setScissorRect(const Rect& rectInPixels)
{
    flush();

    if (pass != nullptr)
        pass->setScissorRect(rectInPixels);
}

void SpriteRenderer::clearScissorRect()
{
    flush();

    if (pass != nullptr)
        pass->clearScissorRect();
}

void SpriteRenderer::flush()
{
    if (instances.size() == 0)
        return;

    if (pass == nullptr || batchTexture == nullptr)
    {
        instances.clear();
        return;
    }

    auto& shader = programFor(batchSampling);

    shader.screenSize = Array {logicalSize.x, logicalSize.y};
    shader.image = *batchTexture;
    shader.setInstances(1, instances.data(), instances.size());

    pass->drawInstanced(shader, instances.size());

    instances.clear();
    batchTexture = nullptr;
}

void SpriteRenderer::addQuad(const GPU::Texture& texture,
                             Point origin,
                             Point edgeX,
                             Point edgeY,
                             float u0,
                             float v0,
                             float u1,
                             float v1,
                             const Color& tint,
                             GPU::TextureSampling sampling)
{
    const auto joinsRun =
        batchTexture == &texture
        && GPU::samplingIndex(batchSampling) == GPU::samplingIndex(sampling);

    if (!joinsRun)
        flush();

    batchTexture = &texture;
    batchSampling = sampling;

    auto& instance = instances.create();

    instance.origin[0] = origin.x;
    instance.origin[1] = origin.y;

    instance.edgeX[0] = edgeX.x;
    instance.edgeX[1] = edgeX.y;

    instance.edgeY[0] = edgeY.x;
    instance.edgeY[1] = edgeY.y;

    instance.uv0[0] = u0;
    instance.uv0[1] = v0;

    instance.uv1[0] = u1;
    instance.uv1[1] = v1;

    instance.tint[0] = tint.r;
    instance.tint[1] = tint.g;
    instance.tint[2] = tint.b;
    instance.tint[3] = tint.a;
}

void SpriteRenderer::drawTexture(const GPU::Texture& texture,
                                 const Rect& dst,
                                 bool flipX,
                                 bool flipY,
                                 const Color& tint,
                                 GPU::TextureSampling sampling)
{
    addQuad(texture,
            {dst.x, dst.y},
            {dst.w, 0.0f},
            {0.0f, dst.h},
            flipX ? 1.0f : 0.0f,
            flipY ? 1.0f : 0.0f,
            flipX ? 0.0f : 1.0f,
            flipY ? 0.0f : 1.0f,
            tint,
            sampling);
}

void SpriteRenderer::drawTexture(const GPU::Texture& texture,
                                 const Rect& src,
                                 const Rect& dst,
                                 const Color& tint,
                                 GPU::TextureSampling sampling)
{
    const auto width = (float) texture.width();
    const auto height = (float) texture.height();

    addQuad(texture,
            {dst.x, dst.y},
            {dst.w, 0.0f},
            {0.0f, dst.h},
            src.x / width,
            src.y / height,
            (src.x + src.w) / width,
            (src.y + src.h) / height,
            tint,
            sampling);
}

void SpriteRenderer::drawTextureQuad(const GPU::Texture& texture,
                                     Point origin,
                                     Point edgeX,
                                     Point edgeY,
                                     const Color& tint,
                                     GPU::TextureSampling sampling)
{
    addQuad(texture, origin, edgeX, edgeY, 0.0f, 0.0f, 1.0f, 1.0f, tint, sampling);
}

void SpriteRenderer::drawNv12Quad(const GPU::Texture& luma,
                                  const GPU::Texture& chroma,
                                  const YuvTransform& transform,
                                  Point origin,
                                  Point edgeX,
                                  Point edgeY,
                                  const Color& tint,
                                  GPU::TextureSampling sampling)
{
    // Queued quads must reach the pass first, or they would draw over the video.
    flush();

    if (pass == nullptr)
        return;

    auto& shader = nv12ProgramFor(sampling);

    shader.screenSize = Array {logicalSize.x, logicalSize.y};
    shader.origin = Array {origin.x, origin.y};
    shader.edgeX = Array {edgeX.x, edgeX.y};
    shader.edgeY = Array {edgeY.x, edgeY.y};
    shader.tint = Array {tint.r, tint.g, tint.b, tint.a};
    shader.yuvRange = Array {transform.lumaOffset,
                             transform.lumaScale,
                             transform.chromaOffset,
                             transform.chromaScale};
    shader.yuvMatrix =
        Array {transform.redV, transform.greenU, transform.greenV, transform.blueU};
    shader.luma = luma;
    shader.chroma = chroma;

    pass->draw(shader);
}

void SpriteRenderer::fillRect(const Rect& rect, const Color& color)
{
    addQuad(white,
            {rect.x, rect.y},
            {rect.w, 0.0f},
            {0.0f, rect.h},
            0.0f,
            0.0f,
            1.0f,
            1.0f,
            color,
            {});
}

void SpriteRenderer::drawRect(const Rect& rect, const Color& color, float thickness)
{
    const auto t = thickness;

    // Sides fit between top and bottom, so translucent corners don't double-blend.
    fillRect({rect.x, rect.y, rect.w, t}, color);
    fillRect({rect.x, rect.y + rect.h - t, rect.w, t}, color);
    fillRect({rect.x, rect.y + t, t, rect.h - 2.0f * t}, color);
    fillRect({rect.x + rect.w - t, rect.y + t, t, rect.h - 2.0f * t}, color);
}

void SpriteRenderer::drawLine(Point a, Point b, const Color& color, float thickness)
{
    const auto delta = b - a;
    const auto length = delta.length();

    if (length <= 0.0f)
        return;

    const auto half = thickness * 0.5f;

    const auto nx = -delta.y / length * half;
    const auto ny = delta.x / length * half;

    addQuad(white,
            {a.x - nx, a.y - ny},
            delta,
            {nx * 2.0f, ny * 2.0f},
            0.0f,
            0.0f,
            1.0f,
            1.0f,
            color,
            {});
}
} // namespace eacp::Sprites
