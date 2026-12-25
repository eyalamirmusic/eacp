#include "Common.h"
#include "Settling.h"

#include <eacp/Core/Threads/RealtimeHandOff.h>

#include <algorithm>

using namespace nano;
using namespace eacp;
using namespace eacp::Threads;

namespace RealtimeTests::HandOffTests
{
constexpr auto blockBytes = 256;
constexpr auto heldValue = std::uint8_t {200};
constexpr auto fallbackValue = std::uint8_t {77};

using Bytes = Array<std::uint8_t, blockBytes>;

Bytes filledWith(std::uint8_t value)
{
    auto bytes = Bytes {};
    std::fill(bytes.begin(), bytes.end(), value);
    return bytes;
}

RealtimeHandOffOptions blockOptions()
{
    auto options = RealtimeHandOffOptions {};
    options.inputBytes = blockBytes;
    options.outputBytes = blockBytes;
    options.parameterBytes = 1;
    options.fallback = [](const HandOffBlock& block)
    { std::fill(block.output.begin(), block.output.end(), fallbackValue); };

    return options;
}

RealtimeHandOff::MakeProcessor adder(Testing::Gate& gate)
{
    auto process = [&gate](const HandOffBlock& block)
    {
        if (block.input[0] == heldValue)
            gate.wait();

        for (auto i = 0; i < block.output.size(); ++i)
            block.output[i] =
                static_cast<std::uint8_t>(block.input[i] + block.parameters[0]);

        return true;
    };

    return [process] { return process; };
}

struct ProbedCaller
{
    HandOffResult exchange(RealtimeHandOff& handOff, std::uint8_t value)
    {
        auto input = filledWith(value);
        auto parameters = Array<std::uint8_t, 1> {};
        parameters[0] = 1;

        auto probe = AllocationProbe {violations};
        return handOff.exchange(input, parameters, output);
    }

    bool outputIs(std::uint8_t value) const
    {
        return std::all_of(output.begin(),
                           output.end(),
                           [value](std::uint8_t byte) { return byte == value; });
    }

    Violations violations;
    Bytes output = filledWith(0);
};

auto tFreshAfterWaking = test("Realtime/handOffWakesItsWorkerAndReadsResults") = []
{
    auto gate = Testing::Gate {};
    auto handOff = RealtimeHandOff {blockOptions(), adder(gate)};
    auto caller = ProbedCaller {};

    for (auto block = 0; block < 100; ++block)
    {
        check(waitUntilSettled(handOff));

        auto result = caller.exchange(handOff, static_cast<std::uint8_t>(block));

        if (block > 0)
        {
            check(result == HandOffResult::Fresh);
            check(caller.outputIs(static_cast<std::uint8_t>(block)));
        }
    }

    check(handOff.missedBlocks() == 0);
    check(caller.violations.count == 0);
};

auto tSpinning = test("Realtime/handOffSpinsForTheSameBlock") = []
{
    auto gate = Testing::Gate {};
    auto options = blockOptions();
    options.latencyBlocks = 0;
    options.deadline = std::chrono::seconds {30};
    options.workerSpin = std::chrono::microseconds {100};
    auto handOff = RealtimeHandOff {options, adder(gate)};
    auto caller = ProbedCaller {};
    check(waitUntilSettled(handOff));

    for (auto block = 0; block < 100; ++block)
    {
        auto value = static_cast<std::uint8_t>(block);
        check(caller.exchange(handOff, value) == HandOffResult::Fresh);
        check(caller.outputIs(static_cast<std::uint8_t>(value + 1)));
    }

    check(caller.violations.count == 0);
};

void checkMissAllocatesNothing(RealtimeHandOffOptions options, std::uint8_t expected)
{
    auto gate = Testing::Gate {};
    options.capacity = 2;
    options.deadline = std::chrono::microseconds {200};
    auto handOff = RealtimeHandOff {options, adder(gate)};
    auto caller = ProbedCaller {};

    check(waitUntilSettled(handOff));
    caller.exchange(handOff, 10);
    check(waitUntilSettled(handOff));
    check(caller.exchange(handOff, heldValue) == HandOffResult::Fresh);
    check(caller.outputIs(11));

    for (auto block = 0; block < 4; ++block)
    {
        check(caller.exchange(handOff, 20) == HandOffResult::Missed);
        check(caller.outputIs(expected));
    }

    check(handOff.missedBlocks() == 4);
    check(handOff.droppedBlocks() == 3);

    gate.open();
    check(waitUntilSettled(handOff));
    caller.exchange(handOff, 30);
    check(waitUntilSettled(handOff));
    check(caller.exchange(handOff, 40) == HandOffResult::Fresh);
    check(caller.outputIs(31));
    check(caller.violations.count == 0);
}

RealtimeHandOffOptions answeringMissesWith(HandOffMiss policy)
{
    auto options = blockOptions();
    options.onMiss = policy;
    return options;
}

auto tRepeatLast = test("Realtime/handOffMissRepeatingAllocatesNothing") = []
{ checkMissAllocatesNothing(answeringMissesWith(HandOffMiss::RepeatLast), 11); };

auto tSilence = test("Realtime/handOffMissSilentAllocatesNothing") = []
{ checkMissAllocatesNothing(answeringMissesWith(HandOffMiss::Silence), 0); };

auto tFallback = test("Realtime/handOffMissFallbackAllocatesNothing") = []
{
    checkMissAllocatesNothing(answeringMissesWith(HandOffMiss::Fallback),
                              fallbackValue);
};

auto tEmptyFallback = test("Realtime/handOffMissEmptyFallbackAllocatesNothing") = []
{
    auto options = answeringMissesWith(HandOffMiss::Fallback);
    options.fallback = nullptr;
    checkMissAllocatesNothing(options, 0);
};
} // namespace RealtimeTests::HandOffTests
