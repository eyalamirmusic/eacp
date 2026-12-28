#include "Common.h"

#include "../Realtime/GainCompute.h"

#include <eacp/TestSupport/ThreadCpuTime.h>

#include <algorithm>
#include <chrono>
#include <optional>
#include <stdexcept>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace RealtimeComputeTests
{
using namespace RealtimeTests;
using Block = RealtimeTests::Block;
using Threads::HandOffResult;

constexpr auto blocks = 32;
constexpr auto policyByte = std::uint8_t {77};

struct RampKernel final : ComputeProgram
{
    RampKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, toFloat(i) * scale);
    }

    Uniform<OutputBuffer> output;
    Uniform<Float> scale;

    EACP_SHADER(output, scale)
};

struct TableKernel final : ComputeProgram
{
    TableKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * table[i] * scale);
    }

    Uniform<InputBuffer> input;
    Uniform<InputBuffer> table;
    Uniform<OutputBuffer> output;
    Uniform<Float> scale;

    EACP_SHADER(input, table, output, scale)
};

struct SlowGainKernel final : ComputeProgram
{
    SlowGainKernel() { compile(); }

    void define() override
    {
        constexpr auto iterations = 500000;

        auto id = threadId();
        auto total = var(0.f);
        auto i = var(0);

        loop(i < iterations,
             [&]
             {
                 total += sin(toFloat(id + toUInt(i)));
                 i += 1;
             });

        write(output, id, input[id] * scale + total);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> scale;

    EACP_SHADER(input, output, scale)
};

using SlowCompute = RealtimeCompute<SlowGainKernel, GainParameters>;
using RampCompute = RealtimeCompute<RampKernel, GainParameters>;
using TableCompute = RealtimeCompute<TableKernel, GainParameters>;

struct Caller
{
    template <typename Compute>
    HandOffResult process(Compute& compute, int block)
    {
        const auto input = rampFrom(block);
        const auto parameters = GainParameters {scaleOf(block)};
        return compute.process(bytesOf(input), parameters, bytesOf(output));
    }

    Block output {};
};

RealtimeComputeOptions withMarkingPolicy(RealtimeComputeOptions options)
{
    options.handOff.onMiss = Threads::HandOffMiss::Fallback;
    options.handOff.fallback = [](const Threads::HandOffBlock& block)
    { std::fill(block.output.begin(), block.output.end(), policyByte); };
    return options;
}

bool isAll(const Block& block, std::uint8_t expected)
{
    const auto bytes = bytesOf(block);
    return std::all_of(bytes.begin(),
                       bytes.end(),
                       [expected](std::uint8_t byte) { return byte == expected; });
}

template <typename Compute>
void checkTookTheBestPath(const Compute& compute)
{
    check(compute.isPrepared() == PreparedCompute::isSupported(Device::shared()));
}

auto tNextBlock = test("RealtimeCompute/answersWithTheBlockBefore") = []
{
    if (!hasDevice())
        return;

    auto compute = GainCompute {nextBlockOptions(), gainSetup()};
    auto caller = Caller {};
    check(waitUntilSettled(compute));
    checkTookTheBestPath(compute);
    check(!compute.isCpuFallbackActive());

    for (auto block = 0; block < blocks; ++block)
    {
        const auto result = caller.process(compute, block);
        check(waitUntilSettled(compute));

        if (block > 0)
        {
            check(result == HandOffResult::Fresh);
            check(caller.output == scaledRamp(block - 1, scaleOf(block - 1)));
        }
    }

    check(compute.missedBlocks() == 0);
};

auto tFreshFinished = test("RealtimeCompute/tellsWhenAFreshResultWasFinished") = []
{
    if (!hasDevice())
        return;

    auto compute = GainCompute {nextBlockOptions(), gainSetup()};
    auto caller = Caller {};
    check(waitUntilSettled(compute));

    const auto sent = Time::Instant::now();
    caller.process(compute, 0);
    check(!compute.lastFreshFinished());
    check(waitUntilSettled(compute));
    const auto settled = Time::Instant::now();

    check(caller.process(compute, 1) == HandOffResult::Fresh);
    const auto finished = compute.lastFreshFinished();
    check(finished && *finished > sent && *finished <= settled);
};

auto tSameBlock = test("RealtimeCompute/answersInTheSameBlock") = []
{
    if (!hasDevice())
        return;

    auto compute = GainCompute {sameBlockOptions(), gainSetup()};
    auto caller = Caller {};
    check(waitUntilSettled(compute));

    for (auto block = 0; block < blocks; ++block)
    {
        check(caller.process(compute, block) == HandOffResult::Fresh);
        check(caller.output == scaledRamp(block, scaleOf(block)));
    }
};

struct WorkerTimes
{
    using Milliseconds = std::chrono::duration<double, std::milli>;

    void noteBlock()
    {
        const auto cpuTime = Testing::threadCpuTime();

        if (!cpuTime)
            return;

        if (!cpuAtFirstBlock)
        {
            cpuAtFirstBlock = *cpuTime;
            sinceFirstBlock.restart();
        }

        cpuMs = Milliseconds {*cpuTime - *cpuAtFirstBlock}.count();
        elapsedMs = sinceFirstBlock.elapsedMilliseconds();
    }

    std::optional<std::chrono::nanoseconds> cpuAtFirstBlock;
    Time::Stopwatch sinceFirstBlock;
    double cpuMs = 0.0;
    double elapsedMs = 0.0;
};

SlowCompute::Setup timedSlowSetup(WorkerTimes& times)
{
    return {.makeBuffers =
                [](RealtimeComputeBuffers& buffers, SlowGainKernel& kernel)
            {
                kernel.input = buffers.make(blockBytes);
                kernel.output = buffers.make(blockBytes);
            },
            .setParameters =
                [&times](SlowGainKernel& kernel, const GainParameters& parameters)
            {
                kernel.scale = parameters.scale;
                times.noteBlock();
            },
            .input = &SlowGainKernel::input,
            .output = &SlowGainKernel::output};
}

auto tWorkerSleeps = test("RealtimeCompute/workerSleepsWhileTheGpuWorks") = []
{
    if (!PreparedCompute::isSupported(Device::shared()))
        return;

    constexpr auto slowBlocks = 16;
    constexpr auto mostCpuShare = 0.25;
    auto times = WorkerTimes {};

    {
        auto compute = SlowCompute {sameBlockOptions(), timedSlowSetup(times)};
        auto caller = Caller {};
        check(waitUntilSettled(compute));
        checkTookTheBestPath(compute);

        for (auto block = 0; block < slowBlocks; ++block)
            check(caller.process(compute, block) == HandOffResult::Fresh);
    }

    check(times.cpuMs <= times.elapsedMs * mostCpuShare);
};

auto tNoInput = test("RealtimeCompute/runsAKernelWithoutInput") = []
{
    if (!hasDevice())
        return;

    auto options = sameBlockOptions();
    options.handOff.inputBytes = 0;

    const auto setup = RampCompute::Setup {
        .makeBuffers = [](RealtimeComputeBuffers& buffers, RampKernel& kernel)
        { kernel.output = buffers.make(blockBytes); },
        .setParameters = [](RampKernel& kernel, const GainParameters& parameters)
        { kernel.scale = parameters.scale; },
        .output = &RampKernel::output};

    auto compute = RampCompute {options, setup};
    auto caller = Caller {};
    check(waitUntilSettled(compute));
    checkTookTheBestPath(compute);

    for (auto block = 0; block < blocks; ++block)
    {
        check(caller.process(compute, block) == HandOffResult::Fresh);
        check(caller.output == scaledRamp(0, scaleOf(block)));
    }
};

void checkRefused(const RealtimeComputeOptions& options,
                  const GainCompute::Setup& setup)
{
    auto compute = GainCompute {withMarkingPolicy(options), setup};
    auto caller = Caller {};
    check(waitUntilRefused(compute));

    check(caller.process(compute, 0) == HandOffResult::Missed);
    check(isAll(caller.output, 0));
    check(caller.process(compute, 1) == HandOffResult::Missed);
    check(isAll(caller.output, policyByte));
    check(!compute.isReady());
    check(!compute.isPrepared());
}

auto tNoOutputBuffer = test("RealtimeCompute/refusesASetupWithoutBuffers") = []
{ checkRefused(nextBlockOptions(), setupWithoutBuffers()); };

auto tNoOutputMember = test("RealtimeCompute/refusesASetupWithoutAnOutput") = []
{
    auto setup = gainSetup();
    setup.output = {};

    checkRefused(nextBlockOptions(), setup);
};

auto tSizeMismatch = test("RealtimeCompute/refusesAnotherBlockSize") = []
{
    auto options = nextBlockOptions();
    options.handOff.inputBytes = blockBytes / 2;

    checkRefused(options, gainSetup());
};

auto tThrowingSetup = test("RealtimeCompute/refusesASetupThatThrows") = []
{
    auto setup = gainSetup();
    setup.makeBuffers = [](RealtimeComputeBuffers&, GainKernel&)
    { throw std::runtime_error {"no buffers"}; };

    checkRefused(nextBlockOptions(), setup);
};

auto tCpuMatchesGpu = test("RealtimeCompute/answersMissesOnTheCpuAsTheGpuWould") = []
{
    if (!hasDevice())
        return;

    auto onGpu = GainCompute {sameBlockOptions(), gainSetup()};
    auto onMiss = GainCompute {cpuOnMissOptions(), gainSetup()};
    check(waitUntilSettled(onGpu));
    check(waitUntilSettled(onMiss));
    check(onMiss.isCpuFallbackActive());

    auto expected = Caller {};
    auto caller = Caller {};
    auto misses = std::uint64_t {0};

    for (auto block = 0; block < blocks; ++block)
    {
        check(expected.process(onGpu, block) == HandOffResult::Fresh);

        if (caller.process(onMiss, block) == HandOffResult::Missed)
            ++misses;

        check(caller.output == expected.output);
    }

    check(misses > 0);
    check(onMiss.missedBlocks() == misses);
};

auto tCpuWhenRefused = test("RealtimeCompute/answersOnTheCpuWhenRefused") = []
{
    auto compute =
        GainCompute {withMarkingPolicy(cpuOnMissOptions()), setupWithoutBuffers()};
    auto caller = Caller {};
    check(compute.isCpuFallbackActive());

    for (auto block = 0; block < blocks; ++block)
    {
        if (block == blocks / 2)
            check(waitUntilRefused(compute));

        check(caller.process(compute, block) == HandOffResult::Missed);
        check(caller.output == scaledRamp(block, scaleOf(block)));
    }
};

auto tCpuBlockBefore = test("RealtimeCompute/answersTheBlockBeforeOnTheCpu") = []
{
    auto options = cpuOnMissOptions();
    options.handOff.latencyBlocks = 1;
    auto compute = GainCompute {options, setupWithoutBuffers()};
    auto caller = Caller {};
    check(compute.isCpuFallbackActive());

    check(caller.process(compute, 0) == HandOffResult::Missed);
    check(isAll(caller.output, 0));

    for (auto block = 1; block < blocks; ++block)
    {
        if (block == blocks / 2)
            check(waitUntilRefused(compute));

        check(caller.process(compute, block) == HandOffResult::Missed);
        check(caller.output == scaledRamp(block - 1, scaleOf(block - 1)));
    }
};

auto tCpuWrongSizes = test("RealtimeCompute/padsOrCutsACpuBlockOfAnotherSize") = []
{
    auto compute = GainCompute {cpuOnMissOptions(), setupWithoutBuffers()};
    const auto parameters = GainParameters {2.f};
    const auto input = rampFrom(1);
    const auto expected = scaledRamp(1, 2.f);
    const auto untouched = rampFrom(1);

    auto output = untouched;
    compute.process(
        bytesOf(input).first(blockBytes / 2), parameters, bytesOf(output));

    for (auto i = 0; i < blockSize; ++i)
        check(output[i] == (i < blockSize / 2 ? expected[i] : 0.f));

    output = untouched;
    compute.process(
        bytesOf(input), parameters, bytesOf(output).first(blockBytes / 2));

    for (auto i = 0; i < blockSize; ++i)
        check(output[i] == (i < blockSize / 2 ? expected[i] : untouched[i]));
};

TableCompute::Setup tableSetup()
{
    return {
        .setParameters = [](TableKernel& kernel, const GainParameters& parameters)
        { kernel.scale = parameters.scale; },
        .input = &TableKernel::input,
        .output = &TableKernel::output};
}

auto tCpuUnboundTable = test("RealtimeCompute/keepsThePolicyForAnUnboundBuffer") = []
{
    auto compute =
        TableCompute {withMarkingPolicy(cpuOnMissOptions()), tableSetup()};
    auto caller = Caller {};
    check(!compute.isCpuFallbackActive());

    caller.process(compute, 0);
    check(isAll(caller.output, policyByte));
};

auto tCpuBoundTable = test("RealtimeCompute/bindsHostBuffersForTheCpu") = []
{
    const auto table = scaledRamp(1, 2.f);

    auto setup = tableSetup();
    setup.bindHostBuffers =
        [&table](CpuCompute::Bindings& bindings, TableKernel& kernel)
    {
        bindings.set(kernel.table,
                     std::span {table.data(), (std::size_t) blockSize});
    };

    auto compute = TableCompute {cpuOnMissOptions(), setup};
    auto caller = Caller {};
    check(compute.isCpuFallbackActive());

    for (auto block = 0; block < blocks; ++block)
    {
        caller.process(compute, block);

        const auto input = rampFrom(block);

        for (auto i = 0; i < blockSize; ++i)
            check(caller.output[i] == input[i] * table[i] * scaleOf(block));
    }
};
} // namespace RealtimeComputeTests
