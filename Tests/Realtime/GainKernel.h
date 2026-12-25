#pragma once

#include <eacp/GPU/GPU.h>

namespace RealtimeTests
{
constexpr auto blockSize = 64;

using Block = eacp::Array<float, blockSize>;

struct GainKernel final : eacp::GPU::ComputeProgram
{
    GainKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * scale);
    }

    eacp::GPU::Uniform<eacp::GPU::InputBuffer> input;
    eacp::GPU::Uniform<eacp::GPU::OutputBuffer> output;
    eacp::GPU::Uniform<eacp::GPU::Float> scale;

    EACP_SHADER(input, output, scale)
};

inline Block rampFrom(int first)
{
    auto block = Block {};

    for (auto i = 0; i < blockSize; ++i)
        block[i] = (float) (first + i);

    return block;
}
} // namespace RealtimeTests
