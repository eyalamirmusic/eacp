#pragma once

#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/Pimpl.h>
#include <eacp/GPU/Frame/RenderPass.h>
#include <eacp/GPU/Pipeline/RenderPipeline.h>

namespace eacp::Sprites
{
// Module-scoped: in eacp they would collide with user types of the same name.
using Graphics::Color;
using Graphics::Point;
using Graphics::Rect;

struct SpriteVertex
{
    float corner[2];
};

struct SpriteInstance
{
    // Logical units.
    float origin[2];
    float edgeX[2];
    float edgeY[2];

    // Normalised texture coordinates.
    float uv0[2];
    float uv1[2];

    float tint[4];
};

struct SpriteShader;
struct Nv12Shader;

// Mirrors Video::YuvTransform field for field.
struct YuvTransform
{
    float lumaOffset = 0.0f;
    float lumaScale = 1.0f;
    float chromaOffset = 0.0f;
    float chromaScale = 1.0f;

    float redV = 0.0f;
    float greenU = 0.0f;
    float greenV = 0.0f;
    float blueU = 0.0f;
};

// Queued quads do not retain their texture: keep it alive until the pass ends.
class SpriteRenderer : public GPU::RenderPass::Participant
{
public:
    // sampleCount and colorFormat must match the render pass's attachment.
    explicit SpriteRenderer(
        Point logicalSizeToUse = {1.0f, 1.0f},
        int sampleCountToUse = 1,
        GPU::PixelFormat colorFormatToUse = GPU::PixelFormat::BGRA8Unorm);

    ~SpriteRenderer() override;

    // Call at the top of every render(), before begin().
    void ensure(Point logicalSizeToUse, int sampleCountToUse);

    // Call once per frame, before any draw call.
    void begin(GPU::RenderPass& passToUse);

    // Optional: the pass does this itself when it ends.
    void end();

    // Call before changing pass state by hand.
    void flush();

    void setLogicalSize(Point size);
    Point getLogicalSize() const;

    // Render-target pixels: scale logical points by GPUView::backingScale().
    void setScissorRect(const Rect& rectInPixels);
    void clearScissorRect();

    // Pass Linear sampling for arbitrary scaling, or it aliases.
    void drawTexture(const GPU::Texture& texture,
                     const Rect& dst,
                     bool flipX = false,
                     bool flipY = false,
                     const Color& tint = Color::white(),
                     GPU::TextureSampling sampling = {});

    // src is in texels.
    void drawTexture(const GPU::Texture& texture,
                     const Rect& src,
                     const Rect& dst,
                     const Color& tint = Color::white(),
                     GPU::TextureSampling sampling = {});

    // origin is where the texture's top-left lands; the edges are its +u and +v.
    void drawTextureQuad(const GPU::Texture& texture,
                         Point origin,
                         Point edgeX,
                         Point edgeY,
                         const Color& tint = Color::white(),
                         GPU::TextureSampling sampling = {});

    // A temporary would be gone before the queued quad is drawn.
    void drawTexture(const GPU::Texture&&,
                     const Rect&,
                     bool = false,
                     bool = false,
                     const Color& = Color::white(),
                     GPU::TextureSampling = {}) = delete;
    void drawTexture(const GPU::Texture&&,
                     const Rect&,
                     const Rect&,
                     const Color& = Color::white(),
                     GPU::TextureSampling = {}) = delete;
    void drawTextureQuad(const GPU::Texture&&,
                         Point,
                         Point,
                         Point,
                         const Color& = Color::white(),
                         GPU::TextureSampling = {}) = delete;

    void drawNv12Quad(const GPU::Texture& luma,
                      const GPU::Texture& chroma,
                      const YuvTransform& transform,
                      Point origin,
                      Point edgeX,
                      Point edgeY,
                      const Color& tint = Color::white(),
                      GPU::TextureSampling sampling = {});

    void fillRect(const Rect& rect, const Color& color);

    // Drawn inside the rect's edges.
    void drawRect(const Rect& rect, const Color& color, float thickness = 1.0f);

    void drawLine(Point a, Point b, const Color& color, float thickness = 1.0f);

private:
    void addQuad(const GPU::Texture& texture,
                 Point origin,
                 Point edgeX,
                 Point edgeY,
                 float u0,
                 float v0,
                 float u1,
                 float v1,
                 const Color& tint,
                 GPU::TextureSampling sampling);

    void flushInto(GPU::RenderPass& endingPass) override;

    void detach();

    SpriteShader& programFor(GPU::TextureSampling sampling);
    Nv12Shader& nv12ProgramFor(GPU::TextureSampling sampling);

    Point logicalSize;
    int sampleCount = 1;
    GPU::PixelFormat colorFormat = GPU::PixelFormat::BGRA8Unorm;

    struct Programs;
    Pimpl<Programs> programs;

    Vector<SpriteInstance> instances;
    const GPU::Texture* batchTexture = nullptr;
    GPU::TextureSampling batchSampling {};

    GPU::Texture white;
    GPU::RenderPass* pass = nullptr;
};
} // namespace eacp::Sprites
