#pragma once

#include "../Buffer/Buffer.h"
#include "../CommandBuffer/CommandBuffer.h"
#include "../Pipeline/ComputePipeline.h"
#include "../Pipeline/RenderPipeline.h"
#include "../Shader/ShaderLibrary.h"
#include "../Shader/ShaderSource.h"
#include "../Texture/Sampler.h"
#include "../Texture/Texture.h"
#include "../Timing/FrameTimer.h"
#include "PowerPreference.h"

#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Utils/Containers.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <typeinfo>

namespace eacp::Graphics
{
class Image;
}

namespace eacp::GPU
{
class Frame;
struct FrameNesting;
// It and all it makes belong to its constructing thread; shared() to the main one.
class Device
{
public:
    Device();

    static Device& shared();

    void assertOwningThread() const;

    Buffer makeBuffer(const void* data,
                      std::int64_t bytes,
                      BufferUsage usage = BufferUsage::Vertex,
                      BufferStorage storage = BufferStorage::Device);

    template <typename T, std::size_t N>
    Buffer makeBuffer(const T (&array)[N], BufferUsage usage = BufferUsage::Vertex)
    {
        return makeBuffer(array, (std::int64_t) sizeof(array), usage);
    }

    template <typename T>
    Buffer makeBuffer(std::span<const T> elements,
                      BufferUsage usage = BufferUsage::Vertex)
    {
        return makeBuffer(
            elements.data(), (std::int64_t) elements.size_bytes(), usage);
    }

    template <typename T>
    Buffer makeBuffer(const Vector<T>& elements,
                      BufferUsage usage = BufferUsage::Vertex)
    {
        return makeBuffer(std::span<const T> {elements.data(), elements.getSize()},
                          usage);
    }

    // Uninitialised.
    Buffer makeBuffer(std::int64_t bytes, BufferUsage usage = BufferUsage::Storage);

    // Shares page-aligned caller memory where Buffer::canAdoptMemory, else copies.
    Buffer makeBufferOverMemory(ExternalMemory memory,
                                BufferUsage usage = BufferUsage::Storage);

    // Tightly packed 4-byte pixels, row 0 at the top; uninitialised when null.
    Texture makeTexture(const TextureDescriptor& descriptor,
                        const void* pixels = nullptr);

    // Any texture type, filled level by level and slice by slice (.dds, .ktx).
    Texture makeTextureFromSubresources(
        const TextureDescriptor& descriptor,
        std::span<const TextureSubresource> subresources);

    // Always RGBA8Unorm; invalid for an invalid or empty image.
    Texture makeTexture(const Graphics::Image& image);

    // Zero-copy over a CVPixelBuffer, invalid off Apple. Keep the texture alive
    // until the passes sampling it are submitted.
    Texture wrapPixelBuffer(void* nativePixelBuffer);

    // Cached per descriptor for this Device's lifetime. Safe from any thread.
    Sampler makeSampler(const SamplerDescriptor& descriptor);

    // False on D3D12 drivers that ignore a sampler table's offset (SAMPLERS.md),
    // where a Sampler bind is dropped.
    bool supportsPerBindSamplers() const;

    // False on the web, where ClampToBorder clamps to the edge.
    bool supportsClampToBorder() const;

    ShaderLibrary makeShaderLibrary(const ShaderSource& source);

    RenderPipeline makeRenderPipeline(const RenderPipelineDescriptor& descriptor);

    ComputePipeline makeComputePipeline(const ShaderLibrary& library);

    ComputePipeline makeComputePipeline(const ShaderLibrary& library,
                                        const PipelineConstants& constants);

    CommandBuffer makeCommandBuffer();

    bool isValid() const;

    // False on the web off main()'s stack, or without eacp-core-nested-pump
    // (Docs/Web.md, "The GPU"). Ask where the read is made.
    bool supportsReadback() const;

    // Bumped when D3D12 rebuilds a removed device, else 0. Owning thread only.
    std::uint64_t backendGeneration() const;

    // Never empty, even on an invalid Device.
    std::string name() const;

    bool supportsSampleCount(int count) const;

    // False on the web, where such a target is invalid.
    bool supportsMultisampledSampleableDepth() const;

    // BC1, BC2, BC3 and BC7. No on most iOS GPUs and below macOS 11 or iOS 16.4.
    bool supportsBlockCompression() const;

    // A texture asked for in a refused format is invalid.
    bool supportsTextureFormat(TextureFormat format) const;

    // Never a block format or RGB9E5Float.
    bool supportsRenderTarget(TextureFormat format) const;

    // In bytes, for ranged storage-buffer binds: 4 on Metal and D3D12, up to 256
    // on Vulkan. An offset off it binds nothing.
    int storageBufferOffsetAlignment() const;

    // 16 on Metal, 8 on D3D12, up to 16 on Vulkan. A bind past it is dropped.
    int maxComputeBufferSlots() const;

    // False on Metal, where drawIndirectCount and drawIndexedIndirectCount are
    // refused.
    bool supportsIndirectCount() const;

    bool supportsOcclusionQueries() const;

    // Hardware only; where false, tracing runs on the compute fallback.
    bool supportsRayQueries() const;

    bool usesRayQueryFallback() const;

    // Applies to structures and programs made from now on. Starts as
    // EACP_RAY_QUERY_FALLBACK says (1 forces it).
    void setRayQueryFallback(bool forced);

    // Not whether the fallback is used: usesRayQueryFallback answers that.
    bool isRayQueryFallbackForced() const;

    // A platform temporal upscaler; where false, TemporalUpscaler runs on the
    // compute fallback. MetalFX's temporal scaler on Apple (macOS 13, iOS 16);
    // false elsewhere for now.
    bool supportsNativeUpscaling() const;

    bool usesUpscalerFallback() const;

    // Applies to upscalers made from now on. Starts as EACP_UPSCALER_FALLBACK
    // says (1 forces it).
    void setUpscalerFallback(bool forced);

    // Not whether the fallback is used: usesUpscalerFallback answers that.
    bool isUpscalerFallbackForced() const;

    // Where false, a SampleCount query only answers whether anything passed.
    bool supportsOcclusionSampleCounts() const;

    // Per render stage. A bind past it is dropped.
    int maxTextureSlots() const;

    // 8 on D3D12. A sampler bound past it samples through its TextureSampling.
    int maxSamplerSlots() const;

    bool supportsVertexTextures() const;

    // True on D3D12 and Vulkan, where the last bind to a slot wins for both.
    bool stagesShareTextureSlots() const;

    // Of a TwoDArray, or cubes times six of a CubeArray.
    int maxTextureLayers() const;

    int maxTextureSize3D() const;

    bool supportsCubeArrays() const;

    // Needed for ColorTarget::layerCount above 1; else all land in layer 0.
    bool supportsLayeredRendering() const;

    // BGRA8Unorm, sRGB, RGB9E5Float and block formats are refused everywhere.
    bool supportsComputeWrite(TextureFormat format) const;

    // Through the writing bind; setInputTexture reads any format without it.
    bool supportsComputeReadWrite(TextureFormat format) const;

    // Always yes on D3D12, which computes f16 in float and rounds.
    bool supportsShaderFloat16() const;

    bool supportsSampleRateShading() const;

    // Never block-compressed, integer or RGB9E5Float; nor sRGB on D3D12.
    bool supportsMipGeneration(TextureFormat format) const;

    // In bytes per group; at least 16 KB anywhere. Zero on an invalid Device.
    int maxThreadgroupMemory() const;

    // Native packed loads, Metal only; ask before choosing which kernel to build.
    bool supportsHalfSimdMatrix() const;
    bool supportsBFloat16SimdMatrix() const;

    void* nativeDevice() const;
    void* nativeQueue() const;

    // A D3D12Context on Windows; null on Metal.
    void* nativeContext() const;

    // Null where there is no CVMetalTextureCache.
    void* nativeTextureCache() const;

    // Null on D3D12.
    void* nativeSampler(TextureSampling sampling) const;

    // Waiting for the newest submission waits for every earlier one too.
    void trackSubmittedWork(void* nativeCommandBuffer);
    void waitForSubmittedWork();

    // False where trackSubmittedWork does nothing: on all but Metal.
    bool hasUnfinishedWork() const;

    std::uint64_t frameIndex() const;

    // Called by Frame's constructor, off-screen frames included.
    void beginFrame();

    // Called first by Frame's constructor and last by its destructor.
    FrameNesting enterFrame(Frame& frame);
    void leaveFrame(const FrameNesting& nesting);

    bool isFrameOpen() const;

    // Labelled passes and the whole frame, a few frames behind.
    const FrameTimings& lastFrameTimings() const;

    // Known only once a frame has begun.
    bool supportsPassTimings() const;

    // Internal: apps read lastFrameTimings().
    FrameTimer& frameTimer();

    int buffersCreated() const;

    // Called by Buffer's constructor.
    void noteBufferCreated();

    // Made under the Device's lock on first use; destroyed with it, newest first.
    // Safe from any thread.
    template <typename T>
    T& perDevice()
    {
        auto make = []() -> std::shared_ptr<void> { return std::make_shared<T>(); };
        return *static_cast<T*>(findOrMakePerDevice(typeid(T), make));
    }

private:
    void followMainThread();

    struct Native;
    Pimpl<Native> impl;

    void* createNativeSampler(const SamplerDescriptor& descriptor);

    struct SamplerCache;
    static std::shared_ptr<SamplerCache> makeSamplerCache();
    std::shared_ptr<SamplerCache> samplers = makeSamplerCache();

    FrameTimer timer;

    std::uint64_t owningThread = Threads::currentThreadId();
    bool mainThreadOwned = false;

    std::uint64_t frameCount = 0;
    int bufferCount = 0;

    Frame* openFrame = nullptr;
    int openFrames = 0;

    static bool rayQueryFallbackRequested();
    bool rayQueryFallbackForced = rayQueryFallbackRequested();

    bool buildsHardwareRayQueries() const;

    static bool upscalerFallbackRequested();
    bool upscalerFallbackForced = upscalerFallbackRequested();

    struct PerDeviceObjects;
    static std::shared_ptr<PerDeviceObjects> makePerDeviceObjects();
    void* findOrMakePerDevice(const std::type_info& type,
                              std::shared_ptr<void> (*make)());

    // Last, so destroyed first: before the backend device in impl.
    std::shared_ptr<PerDeviceObjects> perDeviceObjects = makePerDeviceObjects();
};
} // namespace eacp::GPU
