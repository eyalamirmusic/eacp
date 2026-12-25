#pragma once

#include "D3D12Context.h"

#include "../Codegen/ShaderBindings.h"
#include "../Codegen/ShaderTypes.h"
#include "../Frame/ComputePass.h"
#include "../Frame/RenderPass.h"

// What the public GPU classes' opaque native handles point to. Not part of
// GPU.h.

namespace eacp::GPU
{

// Uniform slot n is b<n>, input buffer slot n t<n>, output buffer slot n u<n>,
// texture slot n t<n>.
constexpr int maxUniformSlots = 2;
constexpr int maxBufferSlots = ComputePass::portableBufferSlots;

constexpr int shaderModelSamplerRegisters = 16;
constexpr int samplerTableSlots =
    shaderModelSamplerRegisters - RenderPass::samplerRegisterBase;

static_assert(samplerTableSlots <= maxTextureSlots
                  && maxComputeTextureSlots <= samplerTableSlots,
              "a kernel's every texture slot must have a per-bind sampler");

inline UINT renderVertexCBVParam(int slot)
{
    return static_cast<UINT>(slot);
}
inline UINT renderPixelCBVParam(int slot)
{
    return static_cast<UINT>(maxUniformSlots + slot);
}
inline UINT renderTextureParam(int slot)
{
    return static_cast<UINT>(2 * maxUniformSlots + slot);
}

inline UINT renderVertexSRVParam(int slot)
{
    return static_cast<UINT>(2 * maxUniformSlots + maxTextureSlots + slot);
}
inline UINT renderPixelSRVParam(int slot)
{
    return static_cast<UINT>(2 * maxUniformSlots + maxTextureSlots + maxBufferSlots
                             + slot);
}

static_assert(maxTextureSlots <= RenderPass::bufferRegisterBase,
              "render buffer registers must start above every texture slot");

inline UINT renderBufferRegister(int slot)
{
    return static_cast<UINT>(RenderPass::bufferRegisterBase + slot);
}

// Last, so a root signature without the sampler tables keeps every other index.
inline UINT renderSamplerParam(int slot)
{
    return static_cast<UINT>(2 * maxUniformSlots + maxTextureSlots
                             + 2 * maxBufferSlots + slot);
}

constexpr int renderParamCount =
    2 * maxUniformSlots + maxTextureSlots + 2 * maxBufferSlots + samplerTableSlots;

constexpr int rootSignatureDwords = 64;
constexpr int rootDescriptorDwords = 2;

static_assert(rootDescriptorDwords * (2 * maxUniformSlots + 2 * maxBufferSlots)
                      + maxTextureSlots + samplerTableSlots
                  <= rootSignatureDwords,
              "the render root signature must fit in 64 DWORDs");

static_assert(samplingConfigurations <= RenderPass::samplerRegisterBase,
              "per-bind sampler registers must start above the static samplers");

inline UINT samplerRegister(int slot)
{
    return static_cast<UINT>(RenderPass::samplerRegisterBase + slot);
}

inline UINT computeCBVParam(int slot)
{
    return static_cast<UINT>(slot);
}
inline UINT computeSRVParam(int slot)
{
    return static_cast<UINT>(maxUniformSlots + slot);
}
inline UINT computeUAVParam(int slot)
{
    return static_cast<UINT>(maxUniformSlots + maxBufferSlots + slot);
}
inline UINT computeTextureSRVParam(int slot)
{
    return static_cast<UINT>(maxUniformSlots + 2 * maxBufferSlots + slot);
}
inline UINT computeTextureUAVParam(int slot)
{
    return static_cast<UINT>(maxUniformSlots + 2 * maxBufferSlots
                             + maxComputeTextureSlots + slot);
}

inline UINT computeSamplerParam(int slot)
{
    return static_cast<UINT>(maxUniformSlots + 2 * maxBufferSlots
                             + 2 * maxComputeTextureSlots + slot);
}

constexpr int computeParamCount =
    maxUniformSlots + 2 * maxBufferSlots + 3 * maxComputeTextureSlots;

static_assert(rootDescriptorDwords * (maxUniformSlots + 2 * maxBufferSlots)
                      + 3 * maxComputeTextureSlots
                  <= rootSignatureDwords,
              "the compute root signature must fit in 64 DWORDs");

bool hasSamplerTables();

static_assert(maxBufferSlots <= ComputePass::textureRegisterBase,
              "compute texture registers must start above every buffer slot");

inline UINT computeTextureRegister(int slot)
{
    return static_cast<UINT>(ComputePass::textureRegisterBase + slot);
}

// ShaderLibrary::nativeLibrary() points to one.
struct D3D12ShaderProgram
{
    winrt::com_ptr<ID3DBlob> vertexBytecode;
    winrt::com_ptr<ID3DBlob> pixelBytecode;
    winrt::com_ptr<ID3DBlob> computeBytecode;
};

// RenderPipeline::nativeState() points to one.
struct D3D12Pipeline
{
    winrt::com_ptr<ID3D12PipelineState> state;
    D3D12_PRIMITIVE_TOPOLOGY topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    Vector<UINT> strides;
    bool depth = false;
    bool stencil = false;
};

// Slot 0's stride when `slot` has none of its own.
UINT strideForSlot(const Vector<UINT>& strides, int slot);

// Buffer::nativeBuffer() points to one. `state` is tracked per recording.
struct D3D12BufferData
{
    winrt::com_ptr<ID3D12Resource> resource;
    UINT64 size = 0;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    std::uint64_t recordingId = 0;

    // Stays in GENERIC_READ; never transitioned.
    bool uploadHeap = false;
};

// Sampler::nativeSampler() points to one, held for the owning Device's lifetime.
struct D3D12SamplerData
{
    DescriptorSlot slot;
};

// A null handle where there is nothing to bind.
D3D12_GPU_DESCRIPTOR_HANDLE perBindSamplerDescriptor(const Sampler& sampler);

// The resource, clear value, DSV and pipeline DSVFormat must all use this.
DXGI_FORMAT depthAttachmentFormat(bool withStencil);

// Typeless when `sampleable`.
DXGI_FORMAT depthResourceFormat(bool withStencil, bool sampleable);

DXGI_FORMAT depthShaderResourceFormat(bool withStencil);

DXGI_FORMAT depthResolveFormat(bool withStencil);

D3D12_CLEAR_FLAGS depthClearFlags(bool withStencil);

// Made the first time a pass names that image and kept for the texture's life.
struct D3D12SubresourceTargetView
{
    int level = 0;
    int slice = 0;
    int count = 1;
    bool depth = false;
    winrt::com_ptr<ID3D12DescriptorHeap> heap {};
    D3D12_CPU_DESCRIPTOR_HANDLE handle = {};
};

// Texture::nativeTexture() and nativeReadView() point to one.
struct D3D12TextureData
{
    winrt::com_ptr<ID3D12Resource> resource;
    DescriptorSlot srv;

    DescriptorSlot uav;

    winrt::com_ptr<ID3D12DescriptorHeap> rtvHeap;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = {};

    // Rests in RENDER_TARGET; resolved into `resource` at the end of every pass.
    winrt::com_ptr<ID3D12Resource> msaaResource;
    winrt::com_ptr<ID3D12DescriptorHeap> msaaRtvHeap;
    D3D12_CPU_DESCRIPTOR_HANDLE msaaRtv = {};
    D3D12_RESOURCE_STATES msaaState = D3D12_RESOURCE_STATE_RENDER_TARGET;

    DXGI_FORMAT colorFormat = DXGI_FORMAT_R8G8B8A8_UNORM;

    int sampleCount = 1;

    // Rests in DEPTH_WRITE unless the target has sampleableDepth.
    winrt::com_ptr<ID3D12Resource> depthResource;
    winrt::com_ptr<ID3D12DescriptorHeap> dsvHeap;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = {};

    bool depthHasStencil = false;

    DescriptorSlot depthSrv;
    D3D12_RESOURCE_STATES depthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;

    Vector<DescriptorSlot> depthSliceSrvs;

    D3D12_GPU_DESCRIPTOR_HANDLE depthSliceView(int slice) const;

    // On a multisampled target, what depthSrv views and depthState tracks.
    winrt::com_ptr<ID3D12Resource> resolvedDepthResource;
    D3D12_RESOURCE_STATES msaaDepthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;

    // Set only under DriverQuirks::noDepthResolve.
    DescriptorSlot msaaDepthSrv;
    winrt::com_ptr<ID3D12DescriptorHeap> resolvedDsvHeap;
    D3D12_CPU_DESCRIPTOR_HANDLE resolvedDsv = {};

    ID3D12Resource* sampledDepthResource() const
    {
        return resolvedDepthResource != nullptr ? resolvedDepthResource.get()
                                                : depthResource.get();
    }

    // Tracked for the resource's lifetime; change it only through
    // transitionTextureForUse.
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

    Vector<D3D12SubresourceTargetView> targetViews;

    Vector<DescriptorSlot> levelSrvs;
    Vector<DescriptorSlot> levelUavs;

    // Cubes only: each level as a 2D array.
    Vector<DescriptorSlot> arraySrvs;

    bool isRenderTarget() const { return rtv.ptr != 0; }
    bool isComputeWritable() const { return uav.cpu.ptr != 0; }
    bool hasDepth() const { return dsv.ptr != 0; }
    bool hasStencil() const { return hasDepth() && depthHasStencil; }

    bool hasSampleableDepth() const { return hasDepth() && depthSrv.cpu.ptr != 0; }

    bool isMultisampled() const
    {
        return msaaResource != nullptr && msaaRtv.ptr != 0;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE attachmentView() const
    {
        return isMultisampled() ? msaaRtv : rtv;
    }
};

DXGI_FORMAT d3d12TextureFormat(TextureFormat format);

// Zero handles when the view cannot be made.
D3D12_CPU_DESCRIPTOR_HANDLE
d3d12ColorTargetView(D3D12TextureData& texture, int level, int slice, int count);
D3D12_CPU_DESCRIPTOR_HANDLE
d3d12DepthTargetView(D3D12TextureData& texture, int level, int slice, int count);

// On a multisampled target this moves the resolved buffer; the attachment stays
// in DEPTH_WRITE.
void transitionDepthForUse(ID3D12GraphicsCommandList* list,
                           D3D12TextureData& texture,
                           D3D12_RESOURCE_STATES target);

// Owned by GPUView, valid for the Frame's lifetime. The back buffer is in
// PRESENT on entry and must be returned to it before the frame's submit.
struct D3D12Drawable
{
    IDXGISwapChain3* swapChain = nullptr;
    ID3D12Resource* backBuffer = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE backBufferView = {};
    UINT width = 0;
    UINT height = 0;
};

// Owned by GPUView; rests in RENDER_TARGET between frames.
struct D3D12MsaaTarget
{
    ID3D12Resource* texture = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE view = {};
    DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM;
};

// Owned by GPUView; rests in DEPTH_WRITE for its whole lifetime.
struct D3D12DepthTarget
{
    D3D12_CPU_DESCRIPTOR_HANDLE view = {};

    bool stencil = false;
};

// Owned by the pass; `commands` stays owned by the Frame.
struct D3D12Encoder
{
    CommandContext* commands = nullptr;
    Vector<UINT> strides;

    // Null and -1 when the pass is not timed.
    ID3D12QueryHeap* queryHeap = nullptr;
    int endQuery = -1;

    Vector<D3D12TextureData*> resolveTargets {};
};

// `commands` stays owned by the CommandBuffer.
struct D3D12ComputeEncoder
{
    CommandContext* commands = nullptr;

    ID3D12QueryHeap* queryHeap = nullptr;
    int endQuery = -1;
};

template <typename Encoder>
inline void endTimedPass(const Encoder& encoder)
{
    if (encoder.queryHeap == nullptr || encoder.endQuery < 0
        || encoder.commands == nullptr)
        return;

    encoder.commands->list->EndQuery(encoder.queryHeap,
                                     D3D12_QUERY_TYPE_TIMESTAMP,
                                     static_cast<UINT>(encoder.endQuery));
}

void transitionForUse(CommandContext& commands,
                      D3D12BufferData& buffer,
                      D3D12_RESOURCE_STATES target);

// The last row counts at its full pitch, which GetCopyableFootprints' total leaves
// out. `rows` is block rows in a compressed format.
inline UINT64 paddedCopyBytes(const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& placed,
                              UINT rows)
{
    return placed.Offset
           + static_cast<UINT64>(placed.Footprint.RowPitch) * rows
                 * placed.Footprint.Depth;
}

// A read asked of a texture already in another read state is added to it.
void transitionTextureForUse(ID3D12GraphicsCommandList* list,
                             D3D12TextureData& texture,
                             D3D12_RESOURCE_STATES target);

// Before the first dispatch of every compute pass.
void bindComputeRootState(D3D12Context& context, ID3D12GraphicsCommandList* list);

void transition(ID3D12GraphicsCommandList* list,
                ID3D12Resource* resource,
                D3D12_RESOURCE_STATES before,
                D3D12_RESOURCE_STATES after);

void resolveDepthWithShader(CommandContext& commands, D3D12TextureData& texture);

// At the end of every pass. Leaves the target in RESOLVE_DEST, tracked by
// `state`.
void resolveMultisampledTarget(CommandContext& commands, D3D12TextureData& texture);
} // namespace eacp::GPU
