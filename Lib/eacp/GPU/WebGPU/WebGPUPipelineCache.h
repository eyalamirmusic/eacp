#pragma once

#include "../Pipeline/AsyncPipelines.h"

#include <eacp/Core/Utils/Containers.h>

#include <webgpu/webgpu_cpp.h>

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace eacp::GPU
{
class WebGPUContext;

// Set when WebGPU answers late with an error. Shared with the callback, which
// may outlive the object.
struct WebGPURefusal
{
    std::string what;
    bool refused = false;
};

template <typename Pipeline>
struct WebGPUPipelineEntry : WebGPURefusal
{
    // Null while the pipeline is pending or once it is refused.
    Pipeline usable() const { return refused ? Pipeline {} : pipeline; }

    // A refusal in the background may be the browser's passing trouble, so one
    // build on the spot follows it.
    bool isRefusedForGood() const { return refused && builtOnTheSpot; }

    Pipeline pipeline;
    bool pending = true;
    bool builtOnTheSpot = false;
};

using WebGPURenderPipelineEntry =
    std::shared_ptr<WebGPUPipelineEntry<wgpu::RenderPipeline>>;
using WebGPUComputePipelineEntry =
    std::shared_ptr<WebGPUPipelineEntry<wgpu::ComputePipeline>>;

// What a descriptor's module and layout handles stand for: the numbers
// WebGPUPipelineCache::sourceId gives the WGSL, and the bindings laid out
// unfilterable.
struct WebGPUPipelineIdentity
{
    int source = 0;
    int fragmentSource = 0;
    Vector<int> unfilterable;
};

// One per WebGPUContext, and so per Device. Entries live until the context
// goes or the page's device is lost.
class WebGPUPipelineCache
{
public:
    int sourceId(std::string_view wgsl);

    // For WGSL the backend writes itself: compiled once.
    wgpu::ShaderModule moduleFor(WebGPUContext& context, std::string_view wgsl);

    // Never null. Inside an AsyncPipelines::Scope the entry may be pending;
    // outside one it never is.
    WebGPURenderPipelineEntry
        acquire(WebGPUContext& context,
                const wgpu::RenderPipelineDescriptor& descriptor,
                const WebGPUPipelineIdentity& identity);
    WebGPUComputePipelineEntry
        acquire(WebGPUContext& context,
                const wgpu::ComputePipelineDescriptor& descriptor,
                const WebGPUPipelineIdentity& identity);

    // Whether a held entry has to be acquired again before it is used.
    template <typename Pipeline>
    bool mustBuild(const std::shared_ptr<WebGPUPipelineEntry<Pipeline>>& entry) const
    {
        return entry != nullptr && *openScopes == 0
               && (entry->pending || (entry->refused && !entry->builtOnTheSpot));
    }

    AsyncPipelines::Stats stats();

    const std::shared_ptr<int>& getOpenScopes() const { return openScopes; }

private:
    struct Source
    {
        int id = 0;
        wgpu::ShaderModule module;
    };

    template <typename Pipeline>
    using Entries =
        std::unordered_map<std::string,
                           std::shared_ptr<WebGPUPipelineEntry<Pipeline>>>;

    template <typename Pipeline, typename Descriptor>
    std::shared_ptr<WebGPUPipelineEntry<Pipeline>>
        acquireIn(Entries<Pipeline>& entries,
                  WebGPUContext& context,
                  const Descriptor& descriptor,
                  const std::string& key,
                  const char* what);

    Source& sourceOf(std::string_view wgsl);
    bool dropEverythingIfLost();

    std::unordered_map<std::string, Source> sources;
    int lastSourceId = 0;
    Entries<wgpu::RenderPipeline> renderPipelines;
    Entries<wgpu::ComputePipeline> computePipelines;
    std::shared_ptr<int> openScopes = std::make_shared<int>(0);
};
} // namespace eacp::GPU
