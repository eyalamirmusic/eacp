#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace CpuComputeTests
{
using namespace eacp::GPU;

struct DotNormalizeKernel final : ComputeKernel
{
    DotNormalizeKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto normal = normalize(normals.read4(i).xyz());
        write(output, i, dot(normal, lights.read4(i).xyz()));
    }

    Uniform<InputBuffer> normals;
    Uniform<InputBuffer> lights;
    Uniform<OutputBuffer> output;
    EACP_SHADER(normals, lights, output)
};

struct PowKernel final : ComputeKernel
{
    PowKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, pow(bases[i], exponents[i]));
    }

    Uniform<InputBuffer> bases;
    Uniform<InputBuffer> exponents;
    Uniform<OutputBuffer> output;
    EACP_SHADER(bases, exponents, output)
};

struct SineExpKernel final : ComputeKernel
{
    SineExpKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, exp(sin(input[i])));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

struct DampedSineKernel final : ComputeKernel
{
    DampedSineKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = as[i];
        auto b = bs[i];
        write(output, i, a * exp(-b * a) + sin(a * b));
    }

    Uniform<InputBuffer> as;
    Uniform<InputBuffer> bs;
    Uniform<OutputBuffer> output;
    EACP_SHADER(as, bs, output)
};
} // namespace CpuComputeTests
