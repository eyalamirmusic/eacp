#pragma once

#include "GainKernel.h"
#include "Settling.h"

namespace RealtimeTests
{
constexpr auto blockBytes = (int) sizeof(Block);

struct GainParameters
{
    float scale = 0.f;
};

using GainCompute = eacp::GPU::RealtimeCompute<GainKernel, GainParameters>;

inline float scaleOf(int block)
{
    return (float) (block + 1);
}

inline Block scaledRamp(int first, float scale)
{
    auto block = rampFrom(first);

    for (auto& sample: block)
        sample *= scale;

    return block;
}

inline eacp::GPU::RealtimeComputeOptions nextBlockOptions()
{
    auto options = eacp::GPU::RealtimeComputeOptions {.count = blockSize};
    options.handOff.inputBytes = blockBytes;
    options.handOff.outputBytes = blockBytes;
    return options;
}

inline eacp::GPU::RealtimeComputeOptions sameBlockOptions()
{
    auto options = nextBlockOptions();
    options.handOff.latencyBlocks = 0;
    options.handOff.deadline = std::chrono::seconds {30};
    return options;
}

// Asks for each result in the call that sends its block, without waiting.
inline eacp::GPU::RealtimeComputeOptions cpuOnMissOptions()
{
    auto options = nextBlockOptions();
    options.handOff.latencyBlocks = 0;
    options.cpuOnMiss = true;
    return options;
}

inline GainCompute::Setup gainSetup()
{
    return {.makeBuffers =
                [](eacp::GPU::RealtimeComputeBuffers& buffers, GainKernel& kernel)
            {
                kernel.input = buffers.make(blockBytes);
                kernel.output = buffers.make(blockBytes);
            },
            .setParameters = [](GainKernel& kernel, const GainParameters& parameters)
            { kernel.scale = parameters.scale; },
            .input = &GainKernel::input,
            .output = &GainKernel::output};
}

inline GainCompute::Setup setupWithoutBuffers()
{
    auto setup = gainSetup();
    setup.makeBuffers = [](eacp::GPU::RealtimeComputeBuffers&, GainKernel&) {};
    return setup;
}

template <typename Compute>
bool waitUntilRefused(const Compute& compute)
{
    auto isRefused = [&] { return compute.isRefused(); };
    return eacp::Time::waitUntil(
        isRefused, eacp::Testing::threadTestBound, eacp::Time::MS {1});
}

inline eacp::Span<const std::uint8_t> bytesOf(const Block& block)
{
    return {reinterpret_cast<const std::uint8_t*>(block.data()), blockBytes};
}

inline eacp::Span<std::uint8_t> bytesOf(Block& block)
{
    return {reinterpret_cast<std::uint8_t*>(block.data()), blockBytes};
}
} // namespace RealtimeTests
