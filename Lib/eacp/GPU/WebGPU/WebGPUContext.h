#pragma once

#include "../Pipeline/RenderPipeline.h"
#include "../Shader/PipelineConstants.h"
#include "../Texture/Sampler.h"
#include "../Texture/Texture.h"
#include "WebGPUPipelineCache.h"

#include <eacp/Core/Utils/Containers.h>

#include <webgpu/webgpu_cpp.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace eacp::GPU
{
class Buffer;
class Device;
class WebGPUContext;

enum class WebGPUBindingKind
{
    UniformBuffer,
    ReadOnlyStorageBuffer,
    StorageBuffer,
    Texture,
    StorageTexture,
    Sampler
};

struct WebGPUBinding
{
    std::string name;
    int binding = 0;
    WebGPUBindingKind kind = WebGPUBindingKind::UniformBuffer;
    wgpu::TextureSampleType sampleType = wgpu::TextureSampleType::Float;
    wgpu::TextureViewDimension dimension = wgpu::TextureViewDimension::e2D;
    bool multisampled = false;
    wgpu::SamplerBindingType samplerType = wgpu::SamplerBindingType::Filtering;
    wgpu::TextureFormat storageFormat = wgpu::TextureFormat::Undefined;
    wgpu::StorageTextureAccess storageAccess = wgpu::StorageTextureAccess::WriteOnly;
};

Vector<WebGPUBinding> scanWgslBindings(std::string_view source);

// Declares each listed texture binding unfilterable-float, and each sampler
// that samples one of them non-filtering.
Vector<WebGPUBinding> withUnfilterableTextures(Vector<WebGPUBinding> bindings,
                                               const Vector<int>& unfilterable,
                                               std::string_view source);

struct WebGPUShaderProgram
{
    wgpu::ShaderModule module;
    Vector<WebGPUBinding> bindings;
    std::string source;
};

struct WebGPUStorageFormat
{
    int binding = 0;
    wgpu::TextureFormat format = wgpu::TextureFormat::Undefined;

    bool operator==(const WebGPUStorageFormat&) const = default;
};

// Declares each storage texture in `source` in the format given for its binding.
std::string withStorageFormats(std::string source,
                               const Vector<WebGPUStorageFormat>& formats);

wgpu::ShaderModule makeWgslModule(const wgpu::Device& device,
                                  std::string_view source);

struct WebGPUBindingLayout
{
    wgpu::BindGroupLayout group;
    wgpu::PipelineLayout pipeline;
    Vector<WebGPUBinding> bindings;

    // The render uniform block, bound at 0 with each draw's offset passed to
    // setBindGroup; -1 for none, always in a compute layout.
    int dynamicBinding = -1;
};

struct WebGPUComputeVariantKey
{
    Vector<WebGPUStorageFormat> storageFormats;
    Vector<int> unfilterable;

    bool operator==(const WebGPUComputeVariantKey&) const = default;
};

struct WebGPUComputePipeline
{
    // Null when it is refused, or pending inside an AsyncPipelines::Scope.
    wgpu::ComputePipeline usablePipeline() const;

    WebGPUComputePipelineEntry entry;
    WebGPUBindingLayout layout;
    const WebGPUPipelineCache* cache = nullptr;

    std::function<WebGPUComputePipelineEntry()> acquire = []
    { return WebGPUComputePipelineEntry {}; };
    std::function<const WebGPUComputePipeline*(const WebGPUComputeVariantKey&)>
        variantFor = [](const WebGPUComputeVariantKey&)
    { return static_cast<const WebGPUComputePipeline*>(nullptr); };
};

struct WebGPURenderPipeline
{
    struct Variant
    {
        wgpu::TextureFormat depthFormat = wgpu::TextureFormat::Undefined;
        Vector<int> unfilterable;
        wgpu::IndexFormat stripIndexFormat = wgpu::IndexFormat::Undefined;
        WebGPURenderPipelineEntry entry;
    };

    struct LayoutVariant
    {
        Vector<int> unfilterable;
        OwningPointer<WebGPUBindingLayout> layout;
    };

    // Pending only inside an AsyncPipelines::Scope.
    WebGPURenderPipelineEntry
        entryFor(wgpu::TextureFormat depthFormat,
                 const Vector<int>& unfilterable = {},
                 wgpu::IndexFormat stripIndexFormat = wgpu::IndexFormat::Undefined);

    // `layout` itself when `unfilterable` is empty.
    const WebGPUBindingLayout& layoutFor(const Vector<int>& unfilterable);

    // `format` for a strip topology, Undefined otherwise.
    wgpu::IndexFormat stripIndexFormatFor(wgpu::IndexFormat format) const;

    WebGPUBindingLayout layout;
    bool isStrip = false;
    const WebGPUPipelineCache* cache = nullptr;
    std::function<WebGPURenderPipelineEntry(
        wgpu::TextureFormat, wgpu::IndexFormat, const Vector<int>&)>
        acquire = [](wgpu::TextureFormat, wgpu::IndexFormat, const Vector<int>&)
    { return WebGPURenderPipelineEntry {}; };
    std::function<WebGPUBindingLayout(const Vector<int>&)> makeLayout =
        [](const Vector<int>&) { return WebGPUBindingLayout {}; };
    Vector<Variant> variants;
    Vector<LayoutVariant> layouts;
    bool valid = false;

private:
    Variant* findVariant(wgpu::TextureFormat depthFormat,
                         const Vector<int>& unfilterable,
                         wgpu::IndexFormat stripIndexFormat);
};

// Keyed by each override's numeric @id; owns the strings the entries point into.
struct WebGPUConstantEntries
{
    explicit WebGPUConstantEntries(const PipelineConstants& constants);

    WebGPUConstantEntries(const WebGPUConstantEntries&) = delete;
    WebGPUConstantEntries& operator=(const WebGPUConstantEntries&) = delete;

    Vector<std::string> keys;
    Vector<wgpu::ConstantEntry> entries;
};

// `bytes` is written to `buffer` in one writeBuffer when the recording is
// submitted; the chunk then returns to the context's pool.
struct WebGPUUniformChunk
{
    wgpu::Buffer buffer;
    std::vector<std::uint8_t> bytes;
    std::uint64_t used = 0;
};

struct WebGPURecording
{
    wgpu::CommandEncoder encoder;
    std::vector<std::unique_ptr<WebGPUUniformChunk>> uniformChunks;
    bool passOpen = false;
};

// A Streaming buffer's writes, held until WebGPUContext::flushStagedWrites.
// A write that continues the one before joins its run.
struct WebGPUStagedBuffer
{
    struct Run
    {
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        std::size_t at = 0; // where in `bytes` the run starts
    };

    wgpu::Buffer buffer;
    std::uint64_t size = 0;
    std::vector<std::uint8_t> bytes;
    std::vector<Run> runs;
    bool queued = false;
};

struct WebGPUUniformSlice
{
    wgpu::Buffer buffer;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;

    bool isValid() const { return buffer != nullptr; }
};

struct WebGPUBufferData
{
    wgpu::Buffer buffer;
    std::uint64_t size = 0;
};

struct WebGPUTextureData
{
    wgpu::Texture texture;
    wgpu::TextureFormat format = wgpu::TextureFormat::Undefined;
    TextureFormat textureFormat = TextureFormat::RGBA8Unorm;
    wgpu::TextureView sampledView;
    wgpu::Texture multisample;
    wgpu::Texture depth;
    wgpu::TextureFormat depthFormat = wgpu::TextureFormat::Undefined;
    TextureType kind = TextureType::TwoD;
    int width = 0;
    int height = 0;
    int depthOrLayers = 1;
    int mipLevels = 1;
    int sampleCount = 1;
    bool renderTarget = false;
    bool computeWrite = false;
    bool sampleableDepth = false;

    bool isValid() const { return texture != nullptr; }
};

// A level of -1 is every level; a slice of -1 every layer.
wgpu::TextureView webgpuSampledView(const WebGPUTextureData& data,
                                    int level = -1,
                                    bool asArray = false);
wgpu::TextureView webgpuStorageView(const WebGPUTextureData& data, int level = 0);
wgpu::TextureView webgpuDepthView(const WebGPUTextureData& data, int slice = -1);
wgpu::TextureView webgpuAttachmentView(const wgpu::Texture& texture,
                                       int level,
                                       int slice,
                                       int layers = 1);

struct WebGPUDrawable
{
    WebGPUTextureData* target = nullptr;
};

struct WebGPUComputeEncoder
{
    WebGPUContext* context = nullptr;
    WebGPURecording* recording = nullptr;
    wgpu::ComputePassEncoder pass;
};

struct WebGPURenderEncoder
{
    WebGPUContext* context = nullptr;
    WebGPURecording* recording = nullptr;
    wgpu::RenderPassEncoder pass;
    wgpu::TextureFormat depthFormat = wgpu::TextureFormat::Undefined;
    int width = 0;
    int height = 0;
};

class WebGPUContext;

// A declared binding nothing was bound to takes an empty resource of its kind.
class WebGPUBindingTable
{
public:
    void bindBuffer(int binding,
                    const wgpu::Buffer& buffer,
                    std::uint64_t offset,
                    std::uint64_t size);

    // A new offset alone leaves the group clean.
    void bindDynamicBuffer(int binding,
                           const wgpu::Buffer& buffer,
                           std::uint64_t offset,
                           std::uint64_t size);
    void
        bindView(int binding, const wgpu::TextureView& view, bool filterable = true);
    void bindSampler(int binding, const wgpu::Sampler& sampler, bool filtering);

    bool isDirty() const { return dirty; }

    std::uint32_t offsetOf(int binding) const;

    Vector<int> unfilterableBindings(const Vector<WebGPUBinding>& declared) const;

    bool bindsWritable(const WebGPUBindingLayout& layout,
                       const wgpu::Buffer& buffer) const;

    // Reuses the context's cached group when one is identical. Clears isDirty.
    wgpu::BindGroup makeGroup(WebGPUContext& context,
                              const WebGPUBindingLayout& layout);

private:
    struct Resource
    {
        int binding = 0;
        wgpu::Buffer buffer;
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        wgpu::TextureView view;
        wgpu::Sampler sampler;
        bool filtering = false;
        bool filterable = true;
    };

    Resource& resourceAt(int binding);
    const Resource* findResource(int binding) const;

    Vector<Resource> resources;
    bool dirty = true;
};

class WebGPUContext
{
public:
    WebGPUContext();

    bool isValid() const;

    const wgpu::Device& getDevice() const { return device; }
    const wgpu::Queue& getQueue() const { return queue; }
    const wgpu::Limits& getLimits() const { return limits; }
    const std::string& getAdapterName() const { return adapterName; }

    bool hasFeature(wgpu::FeatureName feature) const;

    bool isFilterable(wgpu::TextureFormat format) const;

    // Holds an indirect dispatch's arguments when their buffer is also bound
    // writable to the dispatch.
    const wgpu::Buffer& getIndirectScratch();

    // On Device::storageBufferOffsetAlignment; a bind off it binds nothing.
    bool isStorageOffset(std::uint64_t offset) const;

    OwningPointer<WebGPURecording> beginRecording();
    void submit(WebGPURecording& recording);

    WebGPUUniformSlice uploadUniforms(WebGPURecording& recording,
                                      const void* data,
                                      std::size_t bytes);

    // Reuses the group made for an identical descriptor.
    wgpu::BindGroup bindGroupFor(const wgpu::BindGroupDescriptor& descriptor);

    // Held until the next flush, or flushed at once past a few megabytes.
    void stageWrite(WebGPUStagedBuffer& staged,
                    const void* data,
                    std::uint64_t bytes,
                    std::uint64_t offset);

    void flushStaged(WebGPUStagedBuffer& staged);

    // Call before submitting.
    void flushStagedWrites();

    // Flushes `staged` before letting it go.
    void forgetStaged(WebGPUStagedBuffer& staged);

    wgpu::Sampler getSampler(TextureSampling sampling);
    wgpu::Sampler makeSampler(const SamplerDescriptor& descriptor);

    // Bound where nothing was; reads zeroes.
    const wgpu::Buffer& getEmptyBuffer(bool writable);
    wgpu::TextureView getEmptyTextureView(const WebGPUBinding& binding);
    wgpu::Sampler getEmptySampler(wgpu::SamplerBindingType type);

    WebGPUBindingLayout makeBindingLayout(const Vector<WebGPUBinding>& bindings,
                                          bool compute);

    WebGPUPipelineCache& pipelines() { return pipelineCache; }

    // Returns at once where it cannot wait.
    void waitIdle();

    // Whether `block` raised no validation error. Where it cannot wait: true,
    // and a later error marks `refusal` refused and is logged.
    bool succeeds(const std::function<void()>& block,
                  std::string* message = nullptr,
                  const std::shared_ptr<WebGPURefusal>& refusal = {});

    // Sets the bytes `mask` selects in the word at `wordOffset` to those of
    // `bits`. Ordered on the queue like writeBuffer.
    void writeWordBytes(const wgpu::Buffer& buffer,
                        std::uint64_t wordOffset,
                        std::uint32_t mask,
                        std::uint32_t bits);

private:
    wgpu::Instance instance;
    wgpu::Device device;
    wgpu::Queue queue;
    wgpu::Limits limits;
    std::string adapterName;

    std::array<wgpu::Sampler, samplingConfigurations> samplers;
    wgpu::Buffer emptyBuffer;
    wgpu::Buffer emptyWritableBuffer;
    wgpu::Buffer indirectScratch;
    wgpu::ComputePipeline wordBytesPipeline;
    Vector<std::pair<std::string, wgpu::TextureView>> emptyViews;
    wgpu::Sampler emptyFiltering;
    wgpu::Sampler emptyComparison;

    std::vector<std::unique_ptr<WebGPUUniformChunk>> uniformPool;

    std::vector<WebGPUStagedBuffer*> stagedBuffers;

    // Entries keep their resources alive until the cache is cleared.
    struct CachedBindGroup
    {
        wgpu::BindGroupLayout layout;
        std::vector<wgpu::BindGroupEntry> entries;
        wgpu::BindGroup group;
    };

    std::unordered_map<std::size_t, std::vector<CachedBindGroup>> bindGroups;
    std::size_t cachedBindGroupCount = 0;

    WebGPUPipelineCache pipelineCache;
};

WebGPUContext& getWebGPUContext(const Device& device);

// True when the executable links eacp-core-nested-pump, this is main()'s stack,
// and no canvas frame is open.
bool webgpuCanWait();

// Open from a canvas frame's texture to its submit; nothing waits meanwhile.
struct WebGPUCanvasFrameScope
{
    WebGPUCanvasFrameScope();
    ~WebGPUCanvasFrameScope();

    WebGPUCanvasFrameScope(const WebGPUCanvasFrameScope&) = delete;
    WebGPUCanvasFrameScope& operator=(const WebGPUCanvasFrameScope&) = delete;
};

bool webgpuCanvasFrameIsOpen();

// Suspends until `done` is set. Returns at once, false, where it cannot wait.
bool webgpuWaitUntil(const bool& done);

// Called from the callback that ends a webgpuWaitUntil.
void webgpuWake(bool& done);

// Logs once per executable.
void webgpuLogReadbackRefused();

wgpu::TextureFormat toWGPUFormat(TextureFormat format);
wgpu::TextureFormat toWGPUFormat(PixelFormat format);
wgpu::CompareFunction toWGPUCompare(CompareFunction compare);
wgpu::TextureViewDimension sampledDimension(TextureType kind);

bool isFiltering(const SamplerDescriptor& descriptor);
bool isFiltering(TextureSampling sampling);

// Null where it holds none.
WebGPUBufferData* bufferDataOf(const Buffer& buffer);
WebGPUTextureData* textureDataOf(const Texture& texture);

std::uint64_t alignTo(std::uint64_t value, std::uint64_t alignment);

std::size_t toHostSize(std::uint64_t bytes);
} // namespace eacp::GPU
