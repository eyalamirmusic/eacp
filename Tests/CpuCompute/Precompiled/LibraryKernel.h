#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace PrecompiledKernels
{
using namespace eacp;
using namespace eacp::GPU;

struct LibraryKernel final : ComputeKernel
{
    LibraryKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, max(input[i], 0.25f) - amount);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> amount;
    EACP_SHADER(input, output, amount)
};

// In the executable's set and in the library's.
struct SharedKernel final : ComputeKernel
{
    SharedKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, min(input[i], 0.5f) + amount);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> amount;
    EACP_SHADER(input, output, amount)
};

// Defined in the library, so that its archive is linked.
LibraryKernel makeLibraryKernel();
} // namespace PrecompiledKernels
