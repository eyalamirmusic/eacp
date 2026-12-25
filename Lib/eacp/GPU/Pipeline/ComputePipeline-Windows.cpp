#include <eacp/Core/Utils/WinInclude.h>

#include "ComputePipeline.h"

#include "../Device/Device.h"
#include "../Shader/ShaderLibrary.h"
#include "../Windows/D3D12Types.h"

#include <eacp/Core/Utils/Logging.h>

#include <winrt/base.h>

namespace eacp::GPU
{
struct ComputePipeline::Native
{
    Native(Device& device,
           const ShaderLibrary& library,
           const PipelineConstants& constants)
        : context(getD3D12Context(device))
    {
        if (!context.isValid() || context.getComputeRootSignature() == nullptr)
            return;

        auto* program =
            static_cast<D3D12ShaderProgram*>(library.nativeLibrary(constants));

        if (program == nullptr || program->computeBytecode == nullptr)
            return;

        D3D12_COMPUTE_PIPELINE_STATE_DESC desc = {};
        desc.pRootSignature = context.getComputeRootSignature();
        desc.CS.pShaderBytecode = program->computeBytecode->GetBufferPointer();
        desc.CS.BytecodeLength = program->computeBytecode->GetBufferSize();

        const auto hr = context.getDevice()->CreateComputePipelineState(
            &desc, __uuidof(ID3D12PipelineState), state.put_void());

        if (FAILED(hr))
            LOGF("GPU: CreateComputePipelineState failed (0x{:08X}) for {} "
                 "bytes of compute bytecode",
                 static_cast<unsigned>(hr),
                 desc.CS.BytecodeLength);
    }

    // Released once the recordings that bound it have finished.
    ~Native() { context.deferRelease(std::move(state)); }

    D3D12Context& context;
    winrt::com_ptr<ID3D12PipelineState> state;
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
    return impl->state != nullptr;
}

int ComputePipeline::threadExecutionWidth() const
{
    return 0;
}

void* ComputePipeline::nativeState() const
{
    return impl->state.get();
}
} // namespace eacp::GPU
