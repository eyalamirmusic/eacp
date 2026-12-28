#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace PrecompiledKernels
{
using namespace eacp;
using namespace eacp::GPU;

struct ScaleKernel final : ComputeKernel
{
    ScaleKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * amount + 1.0f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> amount;
    EACP_SHADER(input, output, amount)
};

struct SoftClipKernel final : ComputeKernel
{
    SoftClipKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto driven = input[i] * amount;
        write(output, i, driven / (abs(driven) + 1.0f));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> amount;
    EACP_SHADER(input, output, amount)
};

// The generator has no C++ for a barrier.
struct BarrierKernel final : ComputeKernel
{
    BarrierKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * amount);
        storageBarrier();
        write(output, i, output[i] + 1.0f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> amount;
    EACP_SHADER(input, output, amount)
};

struct SineKernel final : ComputeKernel
{
    SineKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, sin(input[i] * amount));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> amount;
    EACP_SHADER(input, output, amount)
};
} // namespace PrecompiledKernels
