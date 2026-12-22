#include "WebGPUPipelineCache.h"
#include "WebGPUContext.h"

#include <eacp/Core/Utils/Logging.h>

#include <emscripten/emscripten.h>

#include <functional>
#include <type_traits>

extern "C" int eacp_webgpu_device_is_lost();

// Reads `descriptor` before it returns, and hands its answer to
// eacp_webgpu_pipeline_answered on a later turn.
extern "C" void eacp_webgpu_create_pipeline_later(int isCompute,
                                                  const void* descriptor,
                                                  void* state);

namespace
{
// Takes over the reference to `pipeline`, which is null when `error` is not.
using PipelineAnswer = std::function<void(void* pipeline, const char* error)>;
} // namespace

extern "C" EMSCRIPTEN_KEEPALIVE void
    eacp_webgpu_pipeline_answered(void* state, void* pipeline, const char* error)
{
    const auto answer =
        std::unique_ptr<PipelineAnswer> {static_cast<PipelineAnswer*>(state)};
    (*answer)(pipeline, error);
}

namespace eacp::GPU
{
namespace
{
// Every value whole and every text length-prefixed, so that equal keys mean
// equal descriptors.
class PipelineKey
{
public:
    template <typename T>
    void add(T value)
    {
        static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>);
        bytes.append(reinterpret_cast<const char*>(&value), sizeof(value));
    }

    void add(wgpu::Bool value) { add(static_cast<bool>(value)); }

    void add(wgpu::OptionalBool value)
    {
        add(value == wgpu::OptionalBool::True);
        add(value == wgpu::OptionalBool::False);
    }

    void add(wgpu::StringView text)
    {
        add(text.length);
        bytes.append(text.data, text.length);
    }

    void add(const WebGPUPipelineIdentity& identity)
    {
        add(identity.source);
        add(identity.fragmentSource);
        add(identity.unfilterable.getSize());

        for (auto binding: identity.unfilterable)
            add(binding);
    }

    void addConstants(const wgpu::ConstantEntry* constants, std::size_t count)
    {
        add(count);

        for (auto i = std::size_t {0}; i < count; ++i)
        {
            add(constants[i].key);
            add(constants[i].value);
        }
    }

    void add(const wgpu::VertexBufferLayout& buffer)
    {
        add(buffer.arrayStride);
        add(buffer.stepMode);
        add(buffer.attributeCount);

        for (auto i = std::size_t {0}; i < buffer.attributeCount; ++i)
        {
            add(buffer.attributes[i].format);
            add(buffer.attributes[i].offset);
            add(buffer.attributes[i].shaderLocation);
        }
    }

    void add(const wgpu::BlendComponent& blend)
    {
        add(blend.operation);
        add(blend.srcFactor);
        add(blend.dstFactor);
    }

    void add(const wgpu::ColorTargetState& target)
    {
        add(target.format);
        add(target.writeMask);
        add(target.blend != nullptr);

        if (target.blend != nullptr)
        {
            add(target.blend->color);
            add(target.blend->alpha);
        }
    }

    void add(const wgpu::StencilFaceState& face)
    {
        add(face.compare);
        add(face.failOp);
        add(face.depthFailOp);
        add(face.passOp);
    }

    void add(const wgpu::DepthStencilState& state)
    {
        add(state.format);
        add(state.depthWriteEnabled);
        add(state.depthCompare);
        add(state.stencilFront);
        add(state.stencilBack);
        add(state.stencilReadMask);
        add(state.stencilWriteMask);
        add(state.depthBias);
        add(state.depthBiasSlopeScale);
        add(state.depthBiasClamp);
    }

    void add(const wgpu::PrimitiveState& primitive)
    {
        add(primitive.topology);
        add(primitive.stripIndexFormat);
        add(primitive.frontFace);
        add(primitive.cullMode);
        add(primitive.unclippedDepth);
    }

    void add(const wgpu::MultisampleState& multisample)
    {
        add(multisample.count);
        add(multisample.mask);
        add(multisample.alphaToCoverageEnabled);
    }

    std::string bytes;
};

std::string keyOf(const wgpu::RenderPipelineDescriptor& descriptor,
                  const WebGPUPipelineIdentity& identity)
{
    auto key = PipelineKey {};
    key.add(identity);

    key.add(descriptor.vertex.entryPoint);
    key.addConstants(descriptor.vertex.constants, descriptor.vertex.constantCount);
    key.add(descriptor.vertex.bufferCount);

    for (auto i = std::size_t {0}; i < descriptor.vertex.bufferCount; ++i)
        key.add(descriptor.vertex.buffers[i]);

    key.add(descriptor.primitive);
    key.add(descriptor.depthStencil != nullptr);

    if (descriptor.depthStencil != nullptr)
        key.add(*descriptor.depthStencil);

    key.add(descriptor.multisample);

    const auto& fragment = *descriptor.fragment;
    key.add(fragment.entryPoint);
    key.addConstants(fragment.constants, fragment.constantCount);
    key.add(fragment.targetCount);

    for (auto i = std::size_t {0}; i < fragment.targetCount; ++i)
        key.add(fragment.targets[i]);

    return key.bytes;
}

std::string keyOf(const wgpu::ComputePipelineDescriptor& descriptor,
                  const WebGPUPipelineIdentity& identity)
{
    auto key = PipelineKey {};
    key.add(identity);
    key.add(descriptor.compute.entryPoint);
    key.addConstants(descriptor.compute.constants, descriptor.compute.constantCount);
    return key.bytes;
}

wgpu::RenderPipeline createPipeline(const wgpu::Device& device,
                                    const wgpu::RenderPipelineDescriptor& descriptor)
{
    return device.CreateRenderPipeline(&descriptor);
}

wgpu::ComputePipeline
    createPipeline(const wgpu::Device& device,
                   const wgpu::ComputePipelineDescriptor& descriptor)
{
    return device.CreateComputePipeline(&descriptor);
}

template <typename Pipeline, typename Descriptor>
void buildNow(WebGPUContext& context,
              const std::shared_ptr<WebGPUPipelineEntry<Pipeline>>& entry,
              const Descriptor& descriptor)
{
    entry->builtOnTheSpot = true;

    auto message = std::string {};
    auto pipeline = Pipeline {};

    const auto built = context.succeeds(
        [&] { pipeline = createPipeline(context.getDevice(), descriptor); },
        &message,
        entry);

    entry->pending = false;
    entry->refused = !built;

    if (built)
    {
        entry->pipeline = pipeline;
        return;
    }

    LOG("WebGPU: ", entry->what, " was refused: ", message);
}

template <typename Pipeline, typename Descriptor>
void buildLater(const std::shared_ptr<WebGPUPipelineEntry<Pipeline>>& entry,
                const Descriptor& descriptor)
{
    const auto answered = [entry](void* made, const char* error)
    {
        using Handle = decltype(Pipeline {}.Get());
        auto pipeline = Pipeline::Acquire(static_cast<Handle>(made));

        if (entry->builtOnTheSpot)
            return;

        entry->pending = false;

        if (error == nullptr)
        {
            entry->pipeline = pipeline;
            return;
        }

        entry->refused = true;
        LOG("WebGPU: ", entry->what, " was refused: ", error);
    };

    constexpr auto isCompute = std::is_same_v<Pipeline, wgpu::ComputePipeline>;
    eacp_webgpu_create_pipeline_later(
        isCompute ? 1 : 0, &descriptor, new PipelineAnswer(answered));
}

template <typename Entries>
void countPipelines(const Entries& entries, AsyncPipelines::Stats& stats)
{
    for (const auto& [key, entry]: entries)
    {
        ++stats.requested;

        if (entry->refused)
            ++stats.failed;
        else if (!entry->pending)
            ++stats.ready;
    }
}
} // namespace

WebGPUPipelineCache::Source& WebGPUPipelineCache::sourceOf(std::string_view wgsl)
{
    auto& source = sources[std::string {wgsl}];

    if (source.id == 0)
        source.id = ++lastSourceId;

    return source;
}

int WebGPUPipelineCache::sourceId(std::string_view wgsl)
{
    return sourceOf(wgsl).id;
}

wgpu::ShaderModule WebGPUPipelineCache::moduleFor(WebGPUContext& context,
                                                  std::string_view wgsl)
{
    auto& source = sourceOf(wgsl);

    if (source.module == nullptr)
        source.module = makeWgslModule(context.getDevice(), wgsl);

    return source.module;
}

bool WebGPUPipelineCache::dropEverythingIfLost()
{
    if (eacp_webgpu_device_is_lost() == 0)
        return false;

    sources.clear();
    renderPipelines.clear();
    computePipelines.clear();
    return true;
}

template <typename Pipeline, typename Descriptor>
std::shared_ptr<WebGPUPipelineEntry<Pipeline>>
    WebGPUPipelineCache::acquireIn(Entries<Pipeline>& entries,
                                   WebGPUContext& context,
                                   const Descriptor& descriptor,
                                   const std::string& key,
                                   const char* what)
{
    const auto makeEntry = [what]
    {
        auto entry = std::make_shared<WebGPUPipelineEntry<Pipeline>>();
        entry->what = what;
        return entry;
    };

    if (dropEverythingIfLost())
    {
        auto uncached = makeEntry();
        buildNow(context, uncached, descriptor);
        return uncached;
    }

    const auto [position, isNew] = entries.try_emplace(key);

    if (isNew)
        position->second = makeEntry();

    const auto entry = position->second;

    if (mustBuild(entry))
        buildNow(context, entry, descriptor);
    else if (isNew)
        buildLater(entry, descriptor);

    return entry;
}

WebGPURenderPipelineEntry
    WebGPUPipelineCache::acquire(WebGPUContext& context,
                                 const wgpu::RenderPipelineDescriptor& descriptor,
                                 const WebGPUPipelineIdentity& identity)
{
    return acquireIn(renderPipelines,
                     context,
                     descriptor,
                     keyOf(descriptor, identity),
                     "a render pipeline");
}

WebGPUComputePipelineEntry
    WebGPUPipelineCache::acquire(WebGPUContext& context,
                                 const wgpu::ComputePipelineDescriptor& descriptor,
                                 const WebGPUPipelineIdentity& identity)
{
    return acquireIn(computePipelines,
                     context,
                     descriptor,
                     keyOf(descriptor, identity),
                     "a compute pipeline");
}

AsyncPipelines::Stats WebGPUPipelineCache::stats()
{
    auto stats = AsyncPipelines::Stats {};

    if (dropEverythingIfLost())
        return stats;

    countPipelines(renderPipelines, stats);
    countPipelines(computePipelines, stats);
    return stats;
}
} // namespace eacp::GPU
