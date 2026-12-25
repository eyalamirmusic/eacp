#include "Common.h"
#include "HandOffBlocks.h"

using namespace nano;

namespace RealtimeHandOffWithoutThreadsTests
{
using namespace HandOffBlocks;

constexpr auto blockCount = 10;

RealtimeHandOff::Processor addOne()
{
    return [](const HandOffBlock& block)
    {
        writeInt(block.output, intFrom(block.input) + 1);
        return true;
    };
}

int inputOf(int block)
{
    return block + 1;
}

int parameterOf(int block)
{
    return block + 3;
}

int fallbackFor(int block)
{
    return -inputOf(block) * parameterOf(block);
}

template <typename ExpectedOutput>
void checkEveryBlockMisses(HandOffMiss onMiss,
                           int latencyBlocks,
                           const ExpectedOutput& expectedOutput)
{
    if (Platform::hasThreads())
        return;

    auto options = oneIntBlocks();
    options.onMiss = onMiss;
    options.latencyBlocks = latencyBlocks;
    auto handOff = RealtimeHandOff {options, addOne};
    check(!handOff.isReady());

    for (auto block = 0; block < blockCount; ++block)
    {
        auto answer = trade(handOff, inputOf(block), parameterOf(block));
        check(isMiss(answer, expectedOutput(block)));
        check(!handOff.isReady());
    }

    check(handOff.missedBlocks() == 0);
    check(handOff.droppedBlocks() == 0);
}

auto tSilence = test("RealtimeHandOffWithoutThreads/silenceGivesZeros") = []
{ checkEveryBlockMisses(HandOffMiss::Silence, 0, [](int) { return 0; }); };

auto tRepeatLast = test("RealtimeHandOffWithoutThreads/repeatLastGivesZeros") = []
{ checkEveryBlockMisses(HandOffMiss::RepeatLast, 0, [](int) { return 0; }); };

auto tFallback =
    test("RealtimeHandOffWithoutThreads/fallbackAnswersTheSameCall") = []
{ checkEveryBlockMisses(HandOffMiss::Fallback, 0, fallbackFor); };

auto tLateFallback =
    test("RealtimeHandOffWithoutThreads/fallbackAnswersThePreviousCall") = []
{
    auto previous = [](int block)
    { return block == 0 ? 0 : fallbackFor(block - 1); };
    checkEveryBlockMisses(HandOffMiss::Fallback, 1, previous);
};
} // namespace RealtimeHandOffWithoutThreadsTests
