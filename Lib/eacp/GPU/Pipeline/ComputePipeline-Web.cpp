#include "ComputePipeline.h"

#include "../Device/Device.h"
#include "../Shader/ShaderLibrary.h"
#include "../WebGPU/WebGPUContext.h"

#include <string>

namespace eacp::GPU
{
struct ComputePipeline::Native
{
    struct Variant
    {
        WebGPUComputeVariantKey key;
        std::string source;
        WebGPUComputePipeline pipeline;
    };

    Native(Device& device,
           const ShaderLibrary& library,
           const PipelineConstants& constantsToUse)
        : context(getWebGPUContext(device))
        , constants(constantsToUse)
        , entry(library.computeEntry())
    {
        auto* compiled = static_cast<WebGPUShaderProgram*>(library.nativeLibrary());

        if (!context.isValid() || compiled == nullptr || compiled->module == nullptr
            || entry.empty())
            return;

        program = *compiled;
        prepare(state, program.source, program.bindings, {});

        state.variantFor = [this](const WebGPUComputeVariantKey& key)
        { return variantFor(key); };
    }

    // `source` must outlive `target`.
    void prepare(WebGPUComputePipeline& target,
                 const std::string& source,
                 const Vector<WebGPUBinding>& bindings,
                 const Vector<int>& unfilterable)
    {
        target.layout = context.makeBindingLayout(bindings, true);
        target.cache = &context.pipelines();
        target.acquire = [this,
                          &source,
                          layout = target.layout.pipeline,
                          identity =
                              WebGPUPipelineIdentity {
                                  .source = context.pipelines().sourceId(source),
                                  .unfilterable = unfilterable}]
        { return acquire(source, layout, identity); };
        target.entry = target.acquire();
    }

    WebGPUComputePipelineEntry acquire(const std::string& source,
                                       const wgpu::PipelineLayout& layout,
                                       const WebGPUPipelineIdentity& identity)
    {
        const auto overrides = WebGPUConstantEntries {constants};
        const auto module = source == program.source
                                ? program.module
                                : context.pipelines().moduleFor(context, source);

        auto descriptor = wgpu::ComputePipelineDescriptor {};
        descriptor.layout = layout;
        descriptor.compute.module = module;
        descriptor.compute.entryPoint =
            wgpu::StringView {entry.data(), entry.size()};
        descriptor.compute.constantCount = overrides.entries.getSize();
        descriptor.compute.constants = overrides.entries.data();

        return context.pipelines().acquire(context, descriptor, identity);
    }

    const WebGPUComputePipeline* variantFor(const WebGPUComputeVariantKey& key)
    {
        for (const auto& variant: variants)
            if (variant->key == key)
                return &variant->pipeline;

        auto& variant = *variants.create(makeOwned<Variant>());
        variant.key = key;
        variant.source = withStorageFormats(program.source, key.storageFormats);

        const auto bindings = withUnfilterableTextures(
            scanWgslBindings(variant.source), key.unfilterable, variant.source);
        prepare(variant.pipeline, variant.source, bindings, key.unfilterable);

        return &variant.pipeline;
    }

    WebGPUContext& context;
    PipelineConstants constants;
    std::string entry;
    WebGPUShaderProgram program;
    WebGPUComputePipeline state;
    Vector<OwningPointer<Variant>> variants;
};

ComputePipeline::ComputePipeline(Device& device, const ShaderLibrary& library)
    : ComputePipeline(device, library, PipelineConstants {})
{
}

ComputePipeline::ComputePipeline(Device& device,
                                 const ShaderLibrary& library,
                                 const PipelineConstants& constants)
    : groupShape(library.threadGroupShape())
    , impl(device, library, constants)
{
}

bool ComputePipeline::isValid() const
{
    return impl->state.entry != nullptr && !impl->state.entry->refused;
}

int ComputePipeline::threadExecutionWidth() const
{
    return 0;
}

void* ComputePipeline::nativeState() const
{
    return const_cast<WebGPUComputePipeline*>(&impl->state);
}
} // namespace eacp::GPU
