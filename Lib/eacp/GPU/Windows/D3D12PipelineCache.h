#pragma once

#include "../Pipeline/RenderPipelineCache.h"

#include <eacp/Core/Utils/Pimpl.h>
#include <eacp/Core/Utils/WinInclude.h>

#include <d3d12.h>

#include <winrt/base.h>

#include <cstdint>

// One per GPU::Device, destroyed with it. Not part of GPU.h.

namespace eacp::GPU
{
class Device;

class D3D12PipelineCache
{
public:
    using State = winrt::com_ptr<ID3D12PipelineState>;

    // Holds references of its own, safe to use from a worker.
    struct Followed
    {
        winrt::com_ptr<ID3D12Device> device;
        winrt::com_ptr<ID3D12RootSignature> renderRootSignature;
        std::uint64_t generation = 0;
    };

    D3D12PipelineCache();
    ~D3D12PipelineCache();

    D3D12PipelineCache(const D3D12PipelineCache&) = delete;
    D3D12PipelineCache& operator=(const D3D12PipelineCache&) = delete;

    static D3D12PipelineCache& of(Device& device);

    // On the owning thread.
    void follow(Device& device);

    // On the owning thread.
    void follow(const Followed& next);

    // From any thread.
    Followed followed() const;

    // On the owning thread, after follow(). `desc` names the followed root
    // signature. Null when it does not build.
    State acquire(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc);

    // From any thread; `desc` names the root signature in `against`. False when
    // it does not build or `against` is no longer the generation followed.
    bool warm(const Followed& against,
              const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc);

    RenderPipelineCache::Stats stats() const;

private:
    struct Impl;
    Pimpl<Impl> impl;
};
} // namespace eacp::GPU
