#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

// The kernel a static library precompiles in a set of its own, which the
// executable linking it, with its own set, has to find at run time too.
namespace SeveralShaderSets
{
using namespace eacp;
using namespace eacp::GPU;

struct LibraryKernel final : ComputeKernel
{
    LibraryKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * 5.f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};

// Defined in the library, so the executable links an object of it as an app
// links the library it calls.
const ShaderSource& getLibraryKernelSource();
} // namespace SeveralShaderSets
