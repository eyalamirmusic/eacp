#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

// The executable's own kernel, precompiled in its own set beside the library's.
namespace SeveralShaderSets
{
using namespace eacp;
using namespace eacp::GPU;

struct ExecutableKernel final : ComputeKernel
{
    ExecutableKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * 7.f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};
} // namespace SeveralShaderSets
