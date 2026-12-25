#include "Common.h"
#include "GainCompute.h"

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using eacp::Threads::HandOffResult;

namespace RealtimeTests::RealtimeComputeTests
{
constexpr auto warmUpBlocks = 4;
constexpr auto measuredBlocks = 64;

struct ProbedCaller
{
    HandOffResult process(GainCompute& compute, int block)
    {
        const auto input = rampFrom(block);
        const auto parameters = GainParameters {scaleOf(block)};
        auto& violations = block < warmUpBlocks ? warmingUp : measured;

        auto probe = AllocationProbe {violations};
        return compute.process(bytesOf(input), parameters, bytesOf(output));
    }

    Violations warmingUp;
    Violations measured;
    Block output {};
};

void traceCaught(const char* what, int caught)
{
    if (isTracing())
        Console::printError(
            Strings::format("RealtimeCompute caller, {}: {} caught over {} blocks",
                            what,
                            caught,
                            measuredBlocks));
}

auto tNextBlock = test("Realtime/computeAnswersWithTheBlockBefore") = []
{
    if (!Device::shared().isValid())
        return;

    auto compute = GainCompute {nextBlockOptions(), gainSetup()};
    auto caller = ProbedCaller {};
    check(waitUntilSettled(compute));

    for (auto block = 0; block < warmUpBlocks + measuredBlocks; ++block)
    {
        const auto result = caller.process(compute, block);
        check(waitUntilSettled(compute));

        if (block > 0)
        {
            check(result == HandOffResult::Fresh);
            check(caller.output == scaledRamp(block - 1, scaleOf(block - 1)));
        }
    }

    traceCaught("next block", caller.measured.count);
    check(caller.measured.count == 0);
};

auto tSameBlock = test("Realtime/computeAnswersInTheSameBlock") = []
{
    if (!Device::shared().isValid())
        return;

    auto compute = GainCompute {sameBlockOptions(), gainSetup()};
    auto caller = ProbedCaller {};
    check(waitUntilSettled(compute));

    for (auto block = 0; block < warmUpBlocks + measuredBlocks; ++block)
    {
        check(caller.process(compute, block) == HandOffResult::Fresh);
        check(caller.output == scaledRamp(block, scaleOf(block)));
    }

    traceCaught("same block", caller.measured.count);
    check(caller.measured.count == 0);
};

auto tCpuOnly = test("Realtime/computeAnswersOnTheCpuWhenRefused") = []
{
    auto compute = GainCompute {cpuOnMissOptions(), setupWithoutBuffers()};
    auto caller = ProbedCaller {};
    check(waitUntilRefused(compute));

    for (auto block = 0; block < warmUpBlocks + measuredBlocks; ++block)
    {
        check(caller.process(compute, block) == HandOffResult::Missed);
        check(caller.output == scaledRamp(block, scaleOf(block)));
    }

    traceCaught("on the CPU", caller.warmingUp.count + caller.measured.count);
    check(caller.warmingUp.count == 0);
    check(caller.measured.count == 0);
};

auto tCpuBlockBefore = test("Realtime/computeAnswersTheBlockBeforeOnTheCpu") = []
{
    auto options = cpuOnMissOptions();
    options.handOff.latencyBlocks = 1;
    auto compute = GainCompute {options, setupWithoutBuffers()};
    auto caller = ProbedCaller {};
    check(waitUntilRefused(compute));

    for (auto block = 0; block < warmUpBlocks + measuredBlocks; ++block)
    {
        check(caller.process(compute, block) == HandOffResult::Missed);
        check(
            caller.output
            == (block == 0 ? Block {} : scaledRamp(block - 1, scaleOf(block - 1))));
    }

    traceCaught("the block before on the CPU",
                caller.warmingUp.count + caller.measured.count);
    check(caller.warmingUp.count == 0);
    check(caller.measured.count == 0);
};

auto tCpuOnMiss = test("Realtime/computeAnswersMissesOnTheCpu") = []
{
    if (!Device::shared().isValid())
        return;

    auto compute = GainCompute {cpuOnMissOptions(), gainSetup()};
    auto caller = ProbedCaller {};
    check(waitUntilSettled(compute));

    for (auto block = 0; block < warmUpBlocks + measuredBlocks; ++block)
    {
        caller.process(compute, block);
        check(caller.output == scaledRamp(block, scaleOf(block)));
    }

    traceCaught("missing on the CPU", caller.measured.count);
    check(compute.missedBlocks() > 0);
    check(caller.measured.count == 0);
};
} // namespace RealtimeTests::RealtimeComputeTests
