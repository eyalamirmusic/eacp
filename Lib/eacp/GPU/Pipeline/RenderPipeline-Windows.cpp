#include <eacp/Core/Utils/WinInclude.h>

#include "RenderPipeline.h"

#include "../Device/Device.h"
#include "../Shader/ShaderLibrary.h"
#include "../Windows/D3D12PipelineCache.h"
#include "../Windows/D3D12Types.h"

#include <winrt/base.h>

#include <cmath>

namespace eacp::GPU
{
namespace
{
D3D12_PRIMITIVE_TOPOLOGY toD3DTopology(PrimitiveTopology topology)
{
    switch (topology)
    {
        case PrimitiveTopology::Triangles:
            return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        case PrimitiveTopology::TriangleStrip:
            return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
        case PrimitiveTopology::Lines:
            return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
        case PrimitiveTopology::LineStrip:
            return D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
        case PrimitiveTopology::Points:
            return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
    }

    return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
}

D3D12_PRIMITIVE_TOPOLOGY_TYPE toTopologyType(PrimitiveTopology topology)
{
    switch (topology)
    {
        case PrimitiveTopology::Triangles:
        case PrimitiveTopology::TriangleStrip:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        case PrimitiveTopology::Lines:
        case PrimitiveTopology::LineStrip:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
        case PrimitiveTopology::Points:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
    }

    return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
}

DXGI_FORMAT toDXGIFormat(VertexFormat format)
{
    switch (format)
    {
        case VertexFormat::Float:
            return DXGI_FORMAT_R32_FLOAT;
        case VertexFormat::Float2:
            return DXGI_FORMAT_R32G32_FLOAT;
        case VertexFormat::Float3:
            return DXGI_FORMAT_R32G32B32_FLOAT;
        case VertexFormat::Float4:
            return DXGI_FORMAT_R32G32B32A32_FLOAT;

        case VertexFormat::UByte4Norm:
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case VertexFormat::Half2:
            return DXGI_FORMAT_R16G16_FLOAT;
        case VertexFormat::Half4:
            return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case VertexFormat::Short2Norm:
            return DXGI_FORMAT_R16G16_SNORM;
        case VertexFormat::Short4Norm:
            return DXGI_FORMAT_R16G16B16A16_SNORM;

        case VertexFormat::UByte:
            return DXGI_FORMAT_R8_UINT;
        case VertexFormat::UByte2:
            return DXGI_FORMAT_R8G8_UINT;
        case VertexFormat::UByte4:
            return DXGI_FORMAT_R8G8B8A8_UINT;
        case VertexFormat::UByteNorm:
            return DXGI_FORMAT_R8_UNORM;
        case VertexFormat::UByte2Norm:
            return DXGI_FORMAT_R8G8_UNORM;
        case VertexFormat::Byte:
            return DXGI_FORMAT_R8_SINT;
        case VertexFormat::Byte2:
            return DXGI_FORMAT_R8G8_SINT;
        case VertexFormat::Byte4:
            return DXGI_FORMAT_R8G8B8A8_SINT;
        case VertexFormat::ByteNorm:
            return DXGI_FORMAT_R8_SNORM;
        case VertexFormat::Byte2Norm:
            return DXGI_FORMAT_R8G8_SNORM;
        case VertexFormat::Byte4Norm:
            return DXGI_FORMAT_R8G8B8A8_SNORM;
        case VertexFormat::UShort:
            return DXGI_FORMAT_R16_UINT;
        case VertexFormat::UShort2:
            return DXGI_FORMAT_R16G16_UINT;
        case VertexFormat::UShort4:
            return DXGI_FORMAT_R16G16B16A16_UINT;
        case VertexFormat::UShortNorm:
            return DXGI_FORMAT_R16_UNORM;
        case VertexFormat::UShort2Norm:
            return DXGI_FORMAT_R16G16_UNORM;
        case VertexFormat::UShort4Norm:
            return DXGI_FORMAT_R16G16B16A16_UNORM;
        case VertexFormat::Short:
            return DXGI_FORMAT_R16_SINT;
        case VertexFormat::Short2:
            return DXGI_FORMAT_R16G16_SINT;
        case VertexFormat::Short4:
            return DXGI_FORMAT_R16G16B16A16_SINT;
        case VertexFormat::ShortNorm:
            return DXGI_FORMAT_R16_SNORM;
        case VertexFormat::Half:
            return DXGI_FORMAT_R16_FLOAT;
        case VertexFormat::UInt1010102Norm:
            return DXGI_FORMAT_R10G10B10A2_UNORM;
        case VertexFormat::UInt:
            return DXGI_FORMAT_R32_UINT;
        case VertexFormat::UInt2:
            return DXGI_FORMAT_R32G32_UINT;
        case VertexFormat::UInt3:
            return DXGI_FORMAT_R32G32B32_UINT;
        case VertexFormat::UInt4:
            return DXGI_FORMAT_R32G32B32A32_UINT;
        case VertexFormat::Int:
            return DXGI_FORMAT_R32_SINT;
        case VertexFormat::Int2:
            return DXGI_FORMAT_R32G32_SINT;
        case VertexFormat::Int3:
            return DXGI_FORMAT_R32G32B32_SINT;
        case VertexFormat::Int4:
            return DXGI_FORMAT_R32G32B32A32_SINT;
    }

    return DXGI_FORMAT_R32G32B32_FLOAT;
}

DXGI_FORMAT toDXGIFormat(PixelFormat format)
{
    return d3d12TextureFormat(textureFormatFor(format));
}

StepRate stepRateForSlot(const VertexLayout& layout, int slot)
{
    if (slot >= 0 && slot < (int) layout.buffers.size())
        return layout.buffers[slot].stepRate;
    return StepRate::PerVertex;
}

// Attribute i binds to the HLSL input with semantic TEXCOORDi.
Vector<D3D12_INPUT_ELEMENT_DESC> makeInputLayout(const VertexLayout& layout)
{
    auto elements = Vector<D3D12_INPUT_ELEMENT_DESC>();

    for (auto i = 0; i < layout.attributes.size(); ++i)
    {
        const auto& attribute = layout.attributes[i];
        auto rate = stepRateForSlot(layout, attribute.bufferIndex);
        auto perInstance = rate == StepRate::PerInstance;

        D3D12_INPUT_ELEMENT_DESC element = {};
        element.SemanticName = "TEXCOORD";
        element.SemanticIndex = static_cast<UINT>(i);
        element.Format = toDXGIFormat(attribute.format);
        element.InputSlot = static_cast<UINT>(attribute.bufferIndex);
        element.AlignedByteOffset = static_cast<UINT>(attribute.offset);
        element.InputSlotClass = perInstance
                                     ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA
                                     : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        element.InstanceDataStepRate = perInstance ? 1 : 0;

        elements.push_back(element);
    }

    return elements;
}

Vector<UINT> makeStrideTable(const VertexLayout& layout)
{
    if (!layout.buffers.empty())
    {
        auto strides = Vector<UINT>();
        strides.reserve(layout.buffers.size());
        for (auto i = 0; i < layout.buffers.size(); ++i)
            strides.push_back(static_cast<UINT>(layout.buffers[i].stride));
        return strides;
    }

    return {static_cast<UINT>(layout.stride)};
}

D3D12_CULL_MODE toD3DCullMode(CullMode mode)
{
    switch (mode)
    {
        case CullMode::None:
            return D3D12_CULL_MODE_NONE;
        case CullMode::Front:
            return D3D12_CULL_MODE_FRONT;
        case CullMode::Back:
            return D3D12_CULL_MODE_BACK;
    }

    return D3D12_CULL_MODE_NONE;
}

D3D12_COMPARISON_FUNC toD3DComparison(CompareFunction compare)
{
    switch (compare)
    {
        case DepthCompare::Never:
            return D3D12_COMPARISON_FUNC_NEVER;
        case DepthCompare::Less:
            return D3D12_COMPARISON_FUNC_LESS;
        case DepthCompare::LessEqual:
            return D3D12_COMPARISON_FUNC_LESS_EQUAL;
        case DepthCompare::Equal:
            return D3D12_COMPARISON_FUNC_EQUAL;
        case DepthCompare::NotEqual:
            return D3D12_COMPARISON_FUNC_NOT_EQUAL;
        case DepthCompare::GreaterEqual:
            return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        case DepthCompare::Greater:
            return D3D12_COMPARISON_FUNC_GREATER;
        case DepthCompare::Always:
            return D3D12_COMPARISON_FUNC_ALWAYS;
    }

    return D3D12_COMPARISON_FUNC_LESS_EQUAL;
}

D3D12_RASTERIZER_DESC makeRasterizerDesc(const RenderPipelineDescriptor& from)
{
    D3D12_RASTERIZER_DESC desc = {};
    desc.FillMode = D3D12_FILL_MODE_SOLID;
    desc.CullMode = toD3DCullMode(from.cullMode);
    desc.FrontCounterClockwise = from.frontFace == Winding::CounterClockwise;
    desc.DepthClipEnable = TRUE;
    desc.MultisampleEnable = from.sampleCount > 1 ? TRUE : FALSE;

    const auto bias = appliedDepthBias(from);
    desc.DepthBias = static_cast<INT>(std::lround(bias.constant));
    desc.SlopeScaledDepthBias = bias.slopeScale;
    desc.DepthBiasClamp = bias.clamp;
    return desc;
}

D3D12_BLEND toD3DBlendFactor(BlendFactor factor)
{
    switch (factor)
    {
        case BlendFactor::Zero:
            return D3D12_BLEND_ZERO;
        case BlendFactor::One:
            return D3D12_BLEND_ONE;
        case BlendFactor::SourceColor:
            return D3D12_BLEND_SRC_COLOR;
        case BlendFactor::OneMinusSourceColor:
            return D3D12_BLEND_INV_SRC_COLOR;
        case BlendFactor::SourceAlpha:
            return D3D12_BLEND_SRC_ALPHA;
        case BlendFactor::OneMinusSourceAlpha:
            return D3D12_BLEND_INV_SRC_ALPHA;
        case BlendFactor::DestinationColor:
            return D3D12_BLEND_DEST_COLOR;
        case BlendFactor::OneMinusDestinationColor:
            return D3D12_BLEND_INV_DEST_COLOR;
        case BlendFactor::DestinationAlpha:
            return D3D12_BLEND_DEST_ALPHA;
        case BlendFactor::OneMinusDestinationAlpha:
            return D3D12_BLEND_INV_DEST_ALPHA;
        case BlendFactor::SourceAlphaSaturated:
            return D3D12_BLEND_SRC_ALPHA_SAT;
    }

    return D3D12_BLEND_ONE;
}

D3D12_BLEND toD3DAlphaBlendFactor(BlendFactor factor)
{
    switch (factor)
    {
        case BlendFactor::SourceColor:
            return D3D12_BLEND_SRC_ALPHA;
        case BlendFactor::OneMinusSourceColor:
            return D3D12_BLEND_INV_SRC_ALPHA;
        case BlendFactor::DestinationColor:
            return D3D12_BLEND_DEST_ALPHA;
        case BlendFactor::OneMinusDestinationColor:
            return D3D12_BLEND_INV_DEST_ALPHA;
        default:
            return toD3DBlendFactor(factor);
    }
}

D3D12_BLEND_OP toD3DBlendOperation(BlendOperation operation)
{
    switch (operation)
    {
        case BlendOperation::Add:
            return D3D12_BLEND_OP_ADD;
        case BlendOperation::Subtract:
            return D3D12_BLEND_OP_SUBTRACT;
        case BlendOperation::ReverseSubtract:
            return D3D12_BLEND_OP_REV_SUBTRACT;
        case BlendOperation::Min:
            return D3D12_BLEND_OP_MIN;
        case BlendOperation::Max:
            return D3D12_BLEND_OP_MAX;
    }

    return D3D12_BLEND_OP_ADD;
}

UINT8 toD3DWriteMask(const ColorWriteMask& mask)
{
    UINT8 value = 0;

    if (mask.red)
        value |= D3D12_COLOR_WRITE_ENABLE_RED;
    if (mask.green)
        value |= D3D12_COLOR_WRITE_ENABLE_GREEN;
    if (mask.blue)
        value |= D3D12_COLOR_WRITE_ENABLE_BLUE;
    if (mask.alpha)
        value |= D3D12_COLOR_WRITE_ENABLE_ALPHA;

    return value;
}

D3D12_RENDER_TARGET_BLEND_DESC makeTargetBlendDesc(const ColorTargetState& from)
{
    D3D12_RENDER_TARGET_BLEND_DESC target = {};
    target.RenderTargetWriteMask = toD3DWriteMask(from.writeMask);

    const auto blend = resolvedBlend(from);

    if (!blend.enabled)
        return target;

    target.BlendEnable = TRUE;
    target.SrcBlend = toD3DBlendFactor(blend.sourceColor);
    target.DestBlend = toD3DBlendFactor(blend.destinationColor);
    target.BlendOp = toD3DBlendOperation(blend.colorOperation);
    target.SrcBlendAlpha = toD3DAlphaBlendFactor(blend.sourceAlpha);
    target.DestBlendAlpha = toD3DAlphaBlendFactor(blend.destinationAlpha);
    target.BlendOpAlpha = toD3DBlendOperation(blend.alphaOperation);

    return target;
}

D3D12_BLEND_DESC makeBlendDesc(const RenderPipelineDescriptor& from,
                               bool hasFragment)
{
    D3D12_BLEND_DESC desc = {};
    desc.IndependentBlendEnable = from.colorTargetCount() > 1 ? TRUE : FALSE;

    for (auto index = 0; index < from.colorTargetCount(); ++index)
        desc.RenderTarget[index] =
            makeTargetBlendDesc(writtenColorTarget(from, index, hasFragment));

    return desc;
}

D3D12_STENCIL_OP toD3DStencilOp(StencilOp op)
{
    switch (op)
    {
        case StencilOp::Keep:
            return D3D12_STENCIL_OP_KEEP;
        case StencilOp::Zero:
            return D3D12_STENCIL_OP_ZERO;
        case StencilOp::Replace:
            return D3D12_STENCIL_OP_REPLACE;
        case StencilOp::IncrementClamp:
            return D3D12_STENCIL_OP_INCR_SAT;
        case StencilOp::DecrementClamp:
            return D3D12_STENCIL_OP_DECR_SAT;
        case StencilOp::Invert:
            return D3D12_STENCIL_OP_INVERT;
        case StencilOp::IncrementWrap:
            return D3D12_STENCIL_OP_INCR;
        case StencilOp::DecrementWrap:
            return D3D12_STENCIL_OP_DECR;
    }

    return D3D12_STENCIL_OP_KEEP;
}

D3D12_DEPTH_STENCILOP_DESC toD3DStencilFace(const StencilFace& face)
{
    D3D12_DEPTH_STENCILOP_DESC desc = {};

    desc.StencilFailOp = toD3DStencilOp(face.stencilFail);
    desc.StencilDepthFailOp = toD3DStencilOp(face.depthFail);
    desc.StencilPassOp = toD3DStencilOp(face.pass);
    desc.StencilFunc = toD3DComparison(face.compare);

    return desc;
}

D3D12_DEPTH_STENCIL_DESC makeDepthStencilDesc(const RenderPipelineDescriptor& from)
{
    D3D12_DEPTH_STENCIL_DESC desc = {};

    if (from.depth)
    {
        desc.DepthEnable = TRUE;
        desc.DepthWriteMask = from.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL
                                              : D3D12_DEPTH_WRITE_MASK_ZERO;
        desc.DepthFunc = toD3DComparison(from.depthCompare);
    }

    if (from.stencil)
    {
        desc.StencilEnable = TRUE;
        desc.StencilReadMask = from.stencilReadMask;
        desc.StencilWriteMask = from.stencilWriteMask;
        desc.FrontFace = toD3DStencilFace(from.stencilFront);
        desc.BackFace = toD3DStencilFace(from.stencilBack);
    }

    return desc;
}

// `desc` points into `inputLayout`.
struct PipelineStateDescription
{
    PipelineStateDescription() = default;
    PipelineStateDescription(const PipelineStateDescription&) = delete;
    PipelineStateDescription& operator=(const PipelineStateDescription&) = delete;

    Vector<D3D12_INPUT_ELEMENT_DESC> inputLayout;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
};

// False when there is nothing to build. Safe on a ShaderWarmUp's worker.
bool describePipelineState(const RenderPipelineDescriptor& descriptor,
                           ID3D12RootSignature* rootSignature,
                           PipelineStateDescription& into)
{
    if (rootSignature == nullptr || descriptor.library == nullptr)
        return false;

    auto* program = static_cast<D3D12ShaderProgram*>(
        descriptor.library->nativeLibrary(descriptor.constants));

    const auto hasFragment = descriptor.library->hasFragment();

    if (program == nullptr || program->vertexBytecode == nullptr
        || (hasFragment && program->pixelBytecode == nullptr))
        return false;

    if (descriptor.colorTargetCount() > maxColorAttachments)
    {
        LOG("D3D12: a pipeline writing ",
            descriptor.colorTargetCount(),
            " colour targets is refused; the most is ",
            maxColorAttachments);
        return false;
    }

    into.inputLayout = makeInputLayout(descriptor.vertexLayout);

    auto& desc = into.desc;
    desc = {};
    desc.pRootSignature = rootSignature;
    desc.VS.pShaderBytecode = program->vertexBytecode->GetBufferPointer();
    desc.VS.BytecodeLength = program->vertexBytecode->GetBufferSize();
    if (hasFragment)
    {
        desc.PS.pShaderBytecode = program->pixelBytecode->GetBufferPointer();
        desc.PS.BytecodeLength = program->pixelBytecode->GetBufferSize();
    }

    desc.BlendState = makeBlendDesc(descriptor, hasFragment);
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState = makeRasterizerDesc(descriptor);
    desc.DepthStencilState = makeDepthStencilDesc(descriptor);
    desc.InputLayout.pInputElementDescs = into.inputLayout.data();
    desc.InputLayout.NumElements = static_cast<UINT>(into.inputLayout.size());
    desc.PrimitiveTopologyType = toTopologyType(descriptor.topology);
    desc.NumRenderTargets = static_cast<UINT>(descriptor.colorTargetCount());

    for (auto index = 0; index < descriptor.colorTargetCount(); ++index)
        desc.RTVFormats[index] = toDXGIFormat(descriptor.colorTarget(index).format);
    desc.DSVFormat = descriptor.depth || descriptor.stencil
                         ? depthAttachmentFormat(descriptor.stencil)
                         : DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count =
        static_cast<UINT>(descriptor.sampleCount > 1 ? descriptor.sampleCount : 1);

    return true;
}
} // namespace

bool RenderPipelineCache::isSupported()
{
    return true;
}

void RenderPipelineCache::follow(Device& device)
{
    D3D12PipelineCache::of(device).follow(device);
}

bool RenderPipelineCache::warm(Device& device,
                               const RenderPipelineDescriptor& descriptor)
{
    auto& cache = D3D12PipelineCache::of(device);
    const auto against = cache.followed();
    auto description = PipelineStateDescription {};

    return describePipelineState(
               descriptor, against.renderRootSignature.get(), description)
           && cache.warm(against, description.desc);
}

RenderPipelineCache::Stats RenderPipelineCache::stats(Device& device)
{
    return D3D12PipelineCache::of(device).stats();
}

struct RenderPipeline::Native
{
    Native(Device& device, const RenderPipelineDescriptor& descriptor)
        : context(getD3D12Context(device))
        , topology(descriptor.topology)
        , cullMode(descriptor.cullMode)
        , frontFace(descriptor.frontFace)
        , depthBias(appliedDepthBias(descriptor))
    {
        pipeline.topology = toD3DTopology(descriptor.topology);
        pipeline.strides = makeStrideTable(descriptor.vertexLayout);
        pipeline.depth = descriptor.depth;
        pipeline.stencil = descriptor.stencil;

        auto description = PipelineStateDescription {};

        if (!context.isValid()
            || !describePipelineState(
                descriptor, context.getRenderRootSignature(), description))
            return;

        auto& cache = D3D12PipelineCache::of(device);
        cache.follow(device);
        pipeline.state = cache.acquire(description.desc);
    }

    // Released once the recordings that bound it have finished.
    ~Native() { context.deferRelease(std::move(pipeline.state)); }

    D3D12Context& context;
    PrimitiveTopology topology = PrimitiveTopology::Triangles;
    CullMode cullMode = CullMode::None;
    Winding frontFace = Winding::CounterClockwise;
    DepthBias depthBias;
    D3D12Pipeline pipeline;
};

RenderPipeline::RenderPipeline(Device& device,
                               const RenderPipelineDescriptor& descriptor)
    : impl(device, descriptor)
{
}

bool RenderPipeline::isValid() const
{
    return impl->pipeline.state != nullptr;
}

PrimitiveTopology RenderPipeline::topology() const
{
    return impl->topology;
}

CullMode RenderPipeline::cullMode() const
{
    return impl->cullMode;
}

Winding RenderPipeline::frontFace() const
{
    return impl->frontFace;
}

DepthBias RenderPipeline::depthBias() const
{
    return impl->depthBias;
}

void* RenderPipeline::nativeState() const
{
    return const_cast<D3D12Pipeline*>(&impl->pipeline);
}

void* RenderPipeline::nativeDepthState() const
{
    return impl->pipeline.depth ? const_cast<D3D12Pipeline*>(&impl->pipeline)
                                : nullptr;
}
} // namespace eacp::GPU
