#pragma once

#include "../Common.h"

#include "../Shader/PipelineConstants.h"
#include "../Texture/Texture.h"
#include "VertexLayout.h"

#include <optional>

namespace eacp::GPU
{
class Device;
class ShaderLibrary;

// A pipeline rendering into a texture uses pixelFormatFor(texture format).
enum class PixelFormat
{
    BGRA8Unorm,
    RGBA8Unorm,
    RGBA16Float,
    RGBA32Float,
    R32Float,

    // The Uint and Sint formats and R32Uint are integer attachments: the
    // fragment returns a uint or an int, and they take no blending.
    R8Unorm,
    RG8Unorm,
    R16Float,
    RG16Float,
    RG32Float,
    R16Unorm,
    R32Uint,
    RGBA8UnormSrgb,
    BGRA8UnormSrgb,
    RG16Unorm,
    RGBA16Unorm,
    RGB10A2Unorm,
    RG11B10Float,
    R8Uint,
    RG8Uint,
    RGBA8Uint,
    R16Uint,
    RG16Uint,
    RGBA16Uint,
    RG32Uint,
    RGBA32Uint,
    R8Sint,
    RG8Sint,
    RGBA8Sint,
    R16Sint,
    RG16Sint,
    RGBA16Sint,
    R32Sint,
    RG32Sint,
    RGBA32Sint
};

// Only for a renderable format (isRenderableFormat).
PixelFormat pixelFormatFor(TextureFormat format);

TextureFormat textureFormatFor(PixelFormat format);

bool isIntegerFormat(PixelFormat format);

enum class PrimitiveTopology
{
    Triangles,
    TriangleStrip,
    Lines,
    LineStrip,
    Points
};

// AlphaBlend is straight-alpha over; Additive is (SRC_ALPHA, ONE).
enum class BlendMode
{
    None,
    AlphaBlend,

    // AlphaBlend whose alpha accumulates coverage: the mode for rendering into
    // a texture that is composited later.
    AlphaBlendOntoTransparent,

    Additive
};

// result = source * sourceFactor <op> destination * destinationFactor
enum class BlendFactor
{
    Zero,
    One,
    SourceColor,
    OneMinusSourceColor,
    SourceAlpha,
    OneMinusSourceAlpha,
    DestinationColor,
    OneMinusDestinationColor,
    DestinationAlpha,
    OneMinusDestinationAlpha,

    // min(sourceAlpha, 1 - destinationAlpha) in all four channels.
    SourceAlphaSaturated
};

// Subtract is source minus destination. Min and Max ignore the factors.
enum class BlendOperation
{
    Add,
    Subtract,
    ReverseSubtract,
    Min,
    Max
};

// The defaults are BlendMode::None, so setting `enabled` alone changes nothing.
struct BlendState
{
    bool enabled = false;

    BlendFactor sourceColor = BlendFactor::One;
    BlendFactor destinationColor = BlendFactor::Zero;
    BlendOperation colorOperation = BlendOperation::Add;

    BlendFactor sourceAlpha = BlendFactor::One;
    BlendFactor destinationAlpha = BlendFactor::Zero;
    BlendOperation alphaOperation = BlendOperation::Add;
};

BlendState blendStateFor(BlendMode mode);

// Applied after the blend.
struct ColorWriteMask
{
    bool red = true;
    bool green = true;
    bool blue = true;
    bool alpha = true;

    static ColorWriteMask none();
};

// Counter-clockwise in clip space (y up) is front-facing by default.
enum class CullMode
{
    None,
    Front,
    Back
};

enum class Winding
{
    CounterClockwise,
    Clockwise
};

// Depth compares against the buffer; stencil against the pass's reference.
enum class CompareFunction
{
    Never,
    Less,
    LessEqual,
    Equal,
    NotEqual,
    GreaterEqual,
    Greater,
    Always
};

using DepthCompare = CompareFunction;

// bias = constant * r + slopeScale * max(|dz/dx|, |dz/dy|), clamped to `clamp`
// unless it is zero; `r` is the depth plane's precision at the primitive's
// depth. A positive bias makes depth larger. D3D12 rounds `constant` to a whole
// unit.
struct DepthBias
{
    float constant = 0.f;
    float slopeScale = 0.f;
    float clamp = 0.f;

    bool isNone() const;
};

enum class StencilOp
{
    Keep,
    Zero,
    Replace,
    IncrementClamp,
    DecrementClamp,
    Invert,
    IncrementWrap,
    DecrementWrap
};

// The defaults always pass and never write.
struct StencilFace
{
    CompareFunction compare = CompareFunction::Always;

    StencilOp stencilFail = StencilOp::Keep;

    // The stencil test passed and the depth test failed.
    StencilOp depthFail = StencilOp::Keep;

    StencilOp pass = StencilOp::Keep;
};

// The fields mean what their namesakes on RenderPipelineDescriptor mean for
// attachment 0.
struct ColorTargetState
{
    PixelFormat format = PixelFormat::RGBA8Unorm;
    BlendMode blendMode = BlendMode::None;
    std::optional<BlendState> blend;
    ColorWriteMask writeMask;
};

struct RenderPipelineDescriptor
{
    const ShaderLibrary* library = nullptr;
    VertexLayout vertexLayout;
    PixelFormat colorFormat = PixelFormat::BGRA8Unorm;
    PrimitiveTopology topology = PrimitiveTopology::Triangles;

    int sampleCount = 1;
    BlendMode blendMode = BlendMode::None;

    // Wins over blendMode when set.
    std::optional<BlendState> blend;

    ColorWriteMask colorWriteMask;

    // Must match the pass: the view needs GPUView::setDepth(true).
    bool depth = false;

    // Ignored unless `depth` is set.
    DepthCompare depthCompare = DepthCompare::LessEqual;
    bool depthWrite = true;

    // Ignored unless `depth` is set.
    DepthBias depthBias;

    // frontFace matters only once cullMode is not None.
    CullMode cullMode = CullMode::None;
    Winding frontFace = Winding::CounterClockwise;

    // Must match the pass: set it on every pipeline drawing into an attachment
    // with a stencil plane, even one that only tests depth. Does not enable the
    // depth test.
    bool stencil = false;

    StencilFace stencilFront;
    StencilFace stencilBack;

    // Shared by both faces.
    unsigned char stencilReadMask = 0xff;
    unsigned char stencilWriteMask = 0xff;

    // Attachments 1 and up, for Frame::beginMultiTargetPass; the count and
    // every format must match the pass.
    Vector<ColorTargetState> extraColorTargets;

    // Values for the library's overridable constants, both stages; the ones
    // left out keep the shader's defaults.
    PipelineConstants constants;

    int colorTargetCount() const;

    ColorTargetState colorTarget(int index) const;
};

// With no fragment stage, only the format is kept.
ColorTargetState writtenColorTarget(const RenderPipelineDescriptor& descriptor,
                                    int index,
                                    bool hasFragment);

BlendState resolvedBlend(const ColorTargetState& target);

// None when the descriptor has no depth test.
DepthBias appliedDepthBias(const RenderPipelineDescriptor& descriptor);

// Create via Device::makeRenderPipeline.
class RenderPipeline
{
public:
    RenderPipeline(Device& device, const RenderPipelineDescriptor& descriptor);

    bool isValid() const;

    PrimitiveTopology topology() const;

    CullMode cullMode() const;
    Winding frontFace() const;

    DepthBias depthBias() const;

    // nativeDepthState() is null when the pipeline has neither a depth nor a
    // stencil plane.
    void* nativeState() const;
    void* nativeDepthState() const;

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
