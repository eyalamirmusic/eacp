#pragma once

#include "PassBinding.h"

#include "../Texture/Sampler.h"
#include "../WebGPU/WebGPUContext.h"

#include <optional>

namespace eacp::GPU
{
struct WebGPUPassSampler
{
    wgpu::Sampler sampler;
    bool filtering = false;
};

// Empty for a Sampler that is not valid.
inline std::optional<WebGPUPassSampler> webgpuSamplerOf(WebGPUContext& context,
                                                        const PassSampler& sampler)
{
    if (sampler.sampler == nullptr)
        return WebGPUPassSampler {context.getSampler(sampler.sampling),
                                  isFiltering(sampler.sampling)};

    if (!sampler.sampler->isValid())
        return std::nullopt;

    return WebGPUPassSampler {
        wgpu::Sampler {static_cast<WGPUSampler>(sampler.sampler->nativeSampler())},
        isFiltering(sampler.sampler->descriptor())};
}
} // namespace eacp::GPU
