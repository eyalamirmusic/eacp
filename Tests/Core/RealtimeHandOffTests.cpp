#include "Common.h"
#include "HandOffBlocks.h"
#include <eacp/TestSupport/Gate.h>

#include <algorithm>
#include <memory>
#include <stdexcept>

using namespace nano;
using namespace eacp::Testing;

namespace RealtimeHandOffTests
{
using namespace HandOffBlocks;

constexpr auto heldInput = 1000;
constexpr auto failingInput = 2000;

// Multiplies the input by the parameter; heldInput waits for the gate and
// failingInput fails.
RealtimeHandOff::MakeProcessor multiplier(Gate& gate)
{
    auto process = [&gate](const HandOffBlock& block)
    {
        auto input = intFrom(block.input);

        if (input == heldInput)
            gate.wait();

        writeInt(block.output, input * intFrom(block.parameters));
        return input != failingInput;
    };

    return [process] { return process; };
}

bool waitUntilSettled(const RealtimeHandOff& handOff)
{
    auto isSettled = [&] { return handOff.isReady() && handOff.isWorkerAsleep(); };
    return Time::waitUntil(isSettled, threadTestBound, Time::MS {1});
}

auto tLatency = test("RealtimeHandOff/resultArrivesLatencyBlocksLater") = []
{
    constexpr auto latency = 2;
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.latencyBlocks = latency;
    auto handOff = RealtimeHandOff {options, multiplier(gate)};

    for (auto block = 0; block < 20; ++block)
    {
        check(waitUntilSettled(handOff));
        auto answer = trade(handOff, block + 1, block + 3);

        if (block < latency)
            check(isMiss(answer, 0));
        else
            check(isFresh(answer, (block + 1 - latency) * (block + 3 - latency)));
    }

    check(handOff.missedBlocks() == 0);
    check(handOff.droppedBlocks() == 0);
};

auto tSameBlock = test("RealtimeHandOff/zeroLatencyAnswersTheSameBlock") = []
{
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.latencyBlocks = 0;
    options.deadline = std::chrono::seconds {30};
    options.workerSpin = std::chrono::microseconds {50};
    auto handOff = RealtimeHandOff {options, multiplier(gate)};
    check(waitUntilSettled(handOff));

    for (auto block = 1; block <= 200; ++block)
        check(isFresh(trade(handOff, block, block + 1), block * (block + 1)));

    check(handOff.missedBlocks() == 0);
};

void checkMissAnsweredWith(HandOffMiss policy, int expectedOutput)
{
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.onMiss = policy;
    auto handOff = RealtimeHandOff {options, multiplier(gate)};

    check(waitUntilSettled(handOff));
    trade(handOff, 7, 2);
    check(waitUntilSettled(handOff));
    check(isFresh(trade(handOff, heldInput), 14));

    check(isMiss(trade(handOff, 5, 3), expectedOutput));
    check(handOff.missedBlocks() == 1);

    gate.open();
    check(waitUntilSettled(handOff));
    check(isFresh(trade(handOff, 6, 3), 15));
    check(waitUntilSettled(handOff));
    check(isFresh(trade(handOff, 8), 18));
    check(handOff.missedBlocks() == 1);
}

auto tRepeatLast = test("RealtimeHandOff/missRepeatsTheLastFreshOutput") = []
{ checkMissAnsweredWith(HandOffMiss::RepeatLast, 14); };

auto tSilence = test("RealtimeHandOff/missIsSilent") = []
{ checkMissAnsweredWith(HandOffMiss::Silence, 0); };

auto tFallback = test("RealtimeHandOff/missRunsTheFallbackOnTheDueBlock") = []
{ checkMissAnsweredWith(HandOffMiss::Fallback, -heldInput); };

// Its fallback gives what multiplier() does.
RealtimeHandOffOptions answeringMissesAsTheWorkerWould(int latencyBlocks)
{
    auto options = oneIntBlocks();
    options.latencyBlocks = latencyBlocks;
    options.onMiss = HandOffMiss::Fallback;
    options.fallback = [](const HandOffBlock& block)
    { writeInt(block.output, intFrom(block.input) * intFrom(block.parameters)); };

    return options;
}

void checkMissLeavesTheStreamWhole(int latency)
{
    constexpr auto blockCount = 20;
    constexpr auto heldBlock = 10;

    auto inputOf = [](int block) { return block == heldBlock ? heldInput : block; };
    auto parameterOf = [](int block) { return block + 2; };

    auto gate = Gate {};
    auto handOff =
        RealtimeHandOff {answeringMissesAsTheWorkerWould(latency), multiplier(gate)};
    auto missedBlock = heldBlock + latency;

    for (auto block = 1; block <= blockCount; ++block)
    {
        if (block == missedBlock + 1)
            gate.open();

        auto isWorkerHeld = block > heldBlock && block <= missedBlock;

        if (!isWorkerHeld)
            check(waitUntilSettled(handOff));

        auto answer = trade(handOff, inputOf(block), parameterOf(block));
        auto due = block - latency;

        if (due < 1)
            check(isMiss(answer, 0));
        else if (block == missedBlock)
            check(isMiss(answer, inputOf(due) * parameterOf(due)));
        else
            check(isFresh(answer, inputOf(due) * parameterOf(due)));
    }

    check(handOff.missedBlocks() == 1);
    check(handOff.droppedBlocks() == 0);
}

auto tWholeStream = test("RealtimeHandOff/missLeavesTheStreamWhole") = []
{ checkMissLeavesTheStreamWhole(1); };

auto tWholeLaterStream = test("RealtimeHandOff/missLeavesALaterStreamWhole") = []
{ checkMissLeavesTheStreamWhole(2); };

auto tFailedBlock = test("RealtimeHandOff/failedBlockIsAMiss") = []
{
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.onMiss = HandOffMiss::Fallback;
    auto handOff = RealtimeHandOff {options, multiplier(gate)};

    check(waitUntilSettled(handOff));
    trade(handOff, failingInput);
    check(waitUntilSettled(handOff));
    check(isMiss(trade(handOff, 4), -failingInput));
    check(handOff.missedBlocks() == 1);
    check(waitUntilSettled(handOff));
    check(isFresh(trade(handOff, 5), 4));
};

auto tFreshFinished = test("RealtimeHandOff/tellsWhenAFreshResultWasFinished") = []
{
    auto gate = Gate {};
    auto handOff = RealtimeHandOff {oneIntBlocks(), multiplier(gate)};
    check(waitUntilSettled(handOff));

    const auto sent = Time::Instant::now();
    trade(handOff, 7);
    check(!handOff.lastFreshFinished());
    check(waitUntilSettled(handOff));
    const auto settled = Time::Instant::now();
    Time::sleepMS(5);

    check(isFresh(trade(handOff, failingInput), 7));
    const auto finished = handOff.lastFreshFinished();
    check(finished && *finished >= sent && *finished <= settled);

    check(waitUntilSettled(handOff));
    check(isMiss(trade(handOff, heldInput), 7));
    check(handOff.lastFreshFinished() == finished);

    check(isMiss(trade(handOff, 8), 7));
    check(handOff.lastFreshFinished() == finished);

    gate.open();
    check(waitUntilSettled(handOff));
    check(isFresh(trade(handOff, 9), 8));
    check(handOff.lastFreshFinished() > finished);
};

auto tPastDeadline = test("RealtimeHandOff/deadlinePasses") = []
{
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.latencyBlocks = 0;
    options.deadline = std::chrono::milliseconds {5};
    auto handOff = RealtimeHandOff {options, multiplier(gate)};
    check(waitUntilSettled(handOff));

    auto stopwatch = Time::Stopwatch {};
    check(isMiss(trade(handOff, heldInput), 0));
    check(stopwatch.elapsedMilliseconds() >= 5.0);
    gate.open();
};

auto tFullQueue = test("RealtimeHandOff/fullQueueDropsBlocks") = []
{
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.capacity = 2;
    auto handOff = RealtimeHandOff {options, multiplier(gate)};

    check(waitUntilSettled(handOff));
    trade(handOff, heldInput);
    trade(handOff, 2);
    check(handOff.droppedBlocks() == 0);
    trade(handOff, 3);
    trade(handOff, 4);
    check(handOff.droppedBlocks() == 2);
    check(handOff.missedBlocks() == 3);

    gate.open();
    check(waitUntilSettled(handOff));
    check(isMiss(trade(handOff, 5), 0));
    check(waitUntilSettled(handOff));
    check(isFresh(trade(handOff, 6), 5));
    check(handOff.droppedBlocks() == 2);
    check(handOff.missedBlocks() == 4);
};

auto tLateBacklog = test("RealtimeHandOff/wholeLateBacklogIsDiscarded") = []
{
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.latencyBlocks = 3;
    options.capacity = 8;
    auto handOff = RealtimeHandOff {options, multiplier(gate)};

    check(waitUntilSettled(handOff));
    trade(handOff, heldInput);

    for (auto block = 1; block < 8; ++block)
        trade(handOff, block);

    check(handOff.droppedBlocks() == 0);
    gate.open();
    check(waitUntilSettled(handOff));

    for (auto block = 8; block < 30; ++block)
    {
        check(isFresh(trade(handOff, block), block - 3));
        check(waitUntilSettled(handOff));
    }
};

auto tStartUp = test("RealtimeHandOff/policyAnswersUntilTheWorkerIsReady") = []
{
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.onMiss = HandOffMiss::Fallback;

    auto makeWhenOpen = [&gate]
    {
        gate.wait();
        return multiplier(gate)();
    };

    auto handOff = RealtimeHandOff {options, makeWhenOpen};
    check(isMiss(trade(handOff, 1), 0));

    for (auto block = 2; block <= 10; ++block)
        check(isMiss(trade(handOff, block), 1 - block));

    check(!handOff.isReady());
    gate.open();
    check(waitUntilSettled(handOff));

    check(isMiss(trade(handOff, 11), -10));
    check(waitUntilSettled(handOff));
    check(isFresh(trade(handOff, 12), 11));
    check(handOff.missedBlocks() == 0);
    check(handOff.droppedBlocks() == 0);
};

auto tSeamlessStart = test("RealtimeHandOff/streamIsWholeAsTheWorkerGetsReady") = []
{
    constexpr auto latency = 2;
    constexpr auto firstBlockWhenReady = 6;
    auto gate = Gate {};
    auto fallbackCalls = 0;
    auto options = answeringMissesAsTheWorkerWould(latency);
    options.fallback = [&, answer = options.fallback](const HandOffBlock& block)
    {
        ++fallbackCalls;
        answer(block);
    };

    auto makeWhenOpen = [&gate]
    {
        gate.wait();
        return multiplier(gate)();
    };

    auto handOff = RealtimeHandOff {options, makeWhenOpen};

    for (auto block = 1; block <= 20; ++block)
    {
        if (block == firstBlockWhenReady)
            gate.open();

        if (block >= firstBlockWhenReady)
            check(waitUntilSettled(handOff));

        auto answer = trade(handOff, block, block + 2);
        auto due = block - latency;

        if (due < 1)
        {
            check(isMiss(answer, 0));
            check(fallbackCalls == 0);
        }
        else if (due < firstBlockWhenReady)
        {
            check(isMiss(answer, due * (due + 2)));
        }
        else
        {
            check(isFresh(answer, due * (due + 2)));
        }
    }

    check(fallbackCalls == firstBlockWhenReady - 1);
    check(handOff.missedBlocks() == 0);
};

struct ThreadRecord
{
    std::uint64_t made = 0;
    std::uint64_t called = 0;
    std::uint64_t destroyed = 0;
};

struct RecordingState
{
    explicit RecordingState(ThreadRecord& recordToUse)
        : record(recordToUse)
    {
        record.made = currentThreadId();
    }

    ~RecordingState() { record.destroyed = currentThreadId(); }

    ThreadRecord& record;
};

auto tProcessorThread = test("RealtimeHandOff/processorLivesOnTheWorker") = []
{
    auto record = ThreadRecord {};

    auto make = [&record]() -> RealtimeHandOff::Processor
    {
        return
            [state = std::make_shared<RecordingState>(record)](const HandOffBlock&)
        {
            state->record.called = currentThreadId();
            return true;
        };
    };

    {
        auto handOff = RealtimeHandOff {oneIntBlocks(), make};
        check(waitUntilSettled(handOff));
        trade(handOff, 1);
        check(waitUntilSettled(handOff));
    }

    check(record.made != currentThreadId());
    check(record.called == record.made);
    check(record.destroyed == record.made);
};

auto tBackToBack = test("RealtimeHandOff/finishedBlockFreesItsSlot") = []
{
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.latencyBlocks = 0;
    options.capacity = 1;
    options.deadline = std::chrono::seconds {30};
    auto handOff = RealtimeHandOff {options, multiplier(gate)};
    check(waitUntilSettled(handOff));

    auto freshBlocks = 0;

    for (auto block = 0; block < 5000; ++block)
        if (isFresh(trade(handOff, block % heldInput, 3), block % heldInput * 3))
            ++freshBlocks;

    check(freshBlocks == 5000);
    check(handOff.droppedBlocks() == 0);
    check(handOff.missedBlocks() == 0);
};

int stressParameter(int block)
{
    return block * 7919 % 1009;
}

int stressOutput(int block, int parameter)
{
    return block * 1024 + parameter;
}

int stressFallback(int block)
{
    return -stressOutput(block, stressParameter(block));
}

void pauseRandomly(Random& random)
{
    if (random.get<int>(0, 2) == 0)
        return;

    for (auto pauses = random.get<int>(0, 500); pauses > 0; --pauses)
        spinPause();
}

struct StressCase
{
    int latencyBlocks = 0;
    std::chrono::nanoseconds deadline {0};
    std::chrono::nanoseconds workerSpin {0};
    HandOffMiss onMiss = HandOffMiss::RepeatLast;
};

void checkFreeRunning(const StressCase& stress)
{
    constexpr auto blockCount = 4000;
    auto processed = std::atomic<int> {0};

    auto process = [&processed](const HandOffBlock& block)
    {
        writeInt(block.output,
                 stressOutput(intFrom(block.input), intFrom(block.parameters)));
        processed.fetch_add(1, std::memory_order_relaxed);
        return true;
    };

    auto options = oneIntBlocks();
    options.capacity = 2;
    options.latencyBlocks = stress.latencyBlocks;
    options.deadline = stress.deadline;
    options.workerSpin = stress.workerSpin;
    options.onMiss = stress.onMiss;
    options.fallback = [](const HandOffBlock& block)
    { writeInt(block.output, stressFallback(intFrom(block.input))); };

    auto handOff = RealtimeHandOff {
        options, [process]() -> RealtimeHandOff::Processor { return process; }};
    check(waitUntilSettled(handOff));

    auto random = Random {17};
    auto lastFreshOutput = 0;
    auto wrongFresh = 0;
    auto wrongMissed = 0;
    auto missed = std::uint64_t {0};
    auto asleepTooEarly = 0;

    auto areAllProcessed = [&](int submitted)
    {
        auto queued = submitted - static_cast<int>(handOff.droppedBlocks());
        return processed.load(std::memory_order_relaxed) == queued;
    };

    for (auto block = 1; block <= blockCount; ++block)
    {
        auto answer = trade(handOff, block, stressParameter(block));
        auto due = block - stress.latencyBlocks;

        if (answer.result == HandOffResult::Fresh)
        {
            lastFreshOutput = stressOutput(due, stressParameter(due));

            if (answer.output != lastFreshOutput)
                ++wrongFresh;
        }
        else
        {
            auto isAnsweredByFallback =
                stress.onMiss == HandOffMiss::Fallback && due >= 1;
            auto expected =
                isAnsweredByFallback ? stressFallback(due) : lastFreshOutput;

            if (answer.output != expected)
                ++wrongMissed;

            if (due >= 1)
                ++missed;
        }

        if (handOff.isWorkerAsleep() && !areAllProcessed(block))
            ++asleepTooEarly;

        pauseRandomly(random);
    }

    check(wrongFresh == 0);
    check(wrongMissed == 0);
    check(asleepTooEarly == 0);
    check(handOff.missedBlocks() == missed);
    check(waitUntilSettled(handOff));
    check(handOff.isWorkerAsleep());
    check(areAllProcessed(blockCount));
}

constexpr auto stressDeadline = std::chrono::microseconds {100};
constexpr auto stressSpin = std::chrono::microseconds {5};

auto tStressSameBlock = test("RealtimeHandOff/freeRunningSameBlock") = []
{ checkFreeRunning({.latencyBlocks = 0, .deadline = stressDeadline}); };

auto tStressSameBlockSpin = test("RealtimeHandOff/freeRunningSameBlockSpinning") = []
{
    checkFreeRunning({.latencyBlocks = 0,
                      .deadline = stressDeadline,
                      .workerSpin = stressSpin,
                      .onMiss = HandOffMiss::Fallback});
};

auto tStressNextBlock = test("RealtimeHandOff/freeRunningNextBlock") = []
{ checkFreeRunning({.latencyBlocks = 1, .onMiss = HandOffMiss::Fallback}); };

auto tStressNextBlockSpin = test("RealtimeHandOff/freeRunningNextBlockSpinning") = []
{ checkFreeRunning({.latencyBlocks = 1, .workerSpin = stressSpin}); };

// Opens `release` from another thread once the destructor is about to run.
void destroyWhileHeld(std::unique_ptr<RealtimeHandOff> handOff, Gate& release)
{
    auto destroying = Gate {};
    auto opener = Thread {[&]
                          {
                              destroying.wait();
                              yieldCurrentThread();
                              release.open();
                          }};

    destroying.open();
    handOff.reset();
    opener.join();
}

auto tDestroyWhileMaking = test("RealtimeHandOff/destroyedWhileMaking") = []
{
    auto entered = Gate {};
    auto release = Gate {};
    auto processed = std::atomic<int> {0};

    auto make = [&]() -> RealtimeHandOff::Processor
    {
        entered.open();
        release.wait();

        return [&processed](const HandOffBlock&)
        {
            ++processed;
            return true;
        };
    };

    auto handOff = std::make_unique<RealtimeHandOff>(oneIntBlocks(), make);
    check(entered.wait());
    check(isMiss(trade(*handOff, 1), 0));
    destroyWhileHeld(std::move(handOff), release);
    check(processed == 0);
};

auto tDestroyWhileSpinning = test("RealtimeHandOff/destroyedWhileSpinning") = []
{
    auto gate = Gate {};
    auto options = oneIntBlocks();
    options.latencyBlocks = 0;
    options.deadline = std::chrono::seconds {30};
    options.workerSpin = std::chrono::hours {1};
    auto handOff = std::make_unique<RealtimeHandOff>(options, multiplier(gate));

    check(Time::waitUntil(
        [&] { return handOff->isReady(); }, threadTestBound, Time::MS {1}));
    check(isFresh(trade(*handOff, 2, 3), 6));
    check(!handOff->isWorkerAsleep());
};

void checkDestroyedWhileProcessing(int queuedBehind)
{
    auto entered = Gate {};
    auto release = Gate {};
    auto finished = std::atomic<int> {0};

    auto process = [&](const HandOffBlock&)
    {
        entered.open();
        release.wait();
        ++finished;
        return true;
    };

    auto handOff = std::make_unique<RealtimeHandOff>(
        oneIntBlocks(),
        [process]() -> RealtimeHandOff::Processor { return process; });
    check(waitUntilSettled(*handOff));
    trade(*handOff, 1);
    check(entered.wait());

    for (auto block = 0; block < queuedBehind; ++block)
        trade(*handOff, 2 + block);

    check(handOff->droppedBlocks() == 0);
    destroyWhileHeld(std::move(handOff), release);
    check(finished >= 1);
    check(finished <= 1 + queuedBehind);
}

auto tDestroyWhileProcessing = test("RealtimeHandOff/destroyedWhileProcessing") = []
{ checkDestroyedWhileProcessing(0); };

auto tDestroyWithQueued = test("RealtimeHandOff/destroyedWithBlocksQueued") = []
{ checkDestroyedWhileProcessing(3); };

void checkNeverReady(const RealtimeHandOff::MakeProcessor& make)
{
    auto called = Gate {};
    auto options = oneIntBlocks();
    options.onMiss = HandOffMiss::Fallback;

    auto handOff = RealtimeHandOff {options,
                                    [&called, make]
                                    {
                                        called.open();
                                        return make();
                                    }};
    check(called.wait());

    for (auto block = 1; block <= 10; ++block)
        check(isMiss(trade(handOff, block), 1 - block));

    check(!handOff.isReady());
    check(!handOff.isWorkerAsleep());
    check(handOff.missedBlocks() == 0);
}

RealtimeHandOff::Processor neverReady()
{
    return {};
}

auto tEmptyProcessor = test("RealtimeHandOff/emptyProcessorIsNeverReady") = []
{ checkNeverReady(neverReady); };

auto tThrowingMake = test("RealtimeHandOff/throwingMakeProcessorIsNeverReady") = []
{
    checkNeverReady([]() -> RealtimeHandOff::Processor
                    { throw std::runtime_error {"no processor"}; });
};

auto tEmptyFallback = test("RealtimeHandOff/emptyFallbackIsSilent") = []
{
    auto options = oneIntBlocks();
    options.onMiss = HandOffMiss::Fallback;
    options.fallback = nullptr;
    auto handOff = RealtimeHandOff {options, neverReady};

    check(isMiss(trade(handOff, 1), 0));
    check(isMiss(trade(handOff, 2), 0));
};

auto tThrowingProcessor = test("RealtimeHandOff/throwingProcessorFailsItsBlock") = []
{
    auto process = [](const HandOffBlock& block)
    {
        auto input = intFrom(block.input);

        if (input == 1)
            throw std::runtime_error {"first block"};

        if (input == 2)
            throw input;

        writeInt(block.output, input);
        return true;
    };

    auto options = oneIntBlocks();
    options.onMiss = HandOffMiss::Fallback;
    auto handOff = RealtimeHandOff {
        options, [process]() -> RealtimeHandOff::Processor { return process; }};

    auto tradeSettled = [&](int input)
    {
        check(waitUntilSettled(handOff));
        return trade(handOff, input);
    };

    tradeSettled(1);
    check(isMiss(tradeSettled(2), -1));
    check(isMiss(tradeSettled(3), -2));
    check(isFresh(tradeSettled(4), 3));
    check(isFresh(tradeSettled(5), 4));
    check(handOff.missedBlocks() == 2);
};

RealtimeHandOffOptions echoOptions()
{
    auto options = RealtimeHandOffOptions {};
    options.inputBytes = 2;
    options.parameterBytes = 1;
    options.outputBytes = 3;
    options.latencyBlocks = 0;
    return options;
}

// False for a block of other sizes than echoOptions() gives.
bool echo(const HandOffBlock& block)
{
    if (block.input.size() != 2 || block.parameters.size() != 1
        || block.output.size() != 3)
        return false;

    block.output[0] = block.input[0];
    block.output[1] = block.input[1];
    block.output[2] = block.parameters[0];
    return true;
}

void checkSpansArePaddedOrCut(RealtimeHandOff& handOff, HandOffResult expected)
{
    constexpr auto guard = std::uint8_t {99};
    using Bytes = Array<std::uint8_t, 4>;

    auto source = Bytes {};
    source[0] = 1;
    source[1] = 2;
    source[2] = 3;
    auto bytes = Span<const std::uint8_t> {source.data(), source.size()};

    auto outputIs = [](const Bytes& output, int a, int b, int c, int d)
    { return output[0] == a && output[1] == b && output[2] == c && output[3] == d; };

    auto guarded = Bytes {};
    std::fill(guarded.begin(), guarded.end(), guard);

    auto longOutput = guarded;
    check(handOff.exchange(bytes, bytes, {longOutput.data(), 4}) == expected);
    check(outputIs(longOutput, 1, 2, 1, 0));

    auto shortOutput = guarded;
    check(handOff.exchange(bytes.subspan(0, 1), {}, {shortOutput.data(), 2})
          == expected);
    check(outputIs(shortOutput, 1, 0, guard, guard));

    check(handOff.exchange({}, bytes, {}) == expected);
}

auto tSpanSizes = test("RealtimeHandOff/wrongSizedSpansArePaddedOrCut") = []
{
    auto options = echoOptions();
    options.deadline = std::chrono::seconds {30};
    auto handOff = RealtimeHandOff {
        options, []() -> RealtimeHandOff::Processor { return echo; }};
    check(waitUntilSettled(handOff));

    checkSpansArePaddedOrCut(handOff, HandOffResult::Fresh);
};

bool startsOnACacheLine(Span<const std::uint8_t> bytes)
{
    return reinterpret_cast<std::uintptr_t>(bytes.data()) % BlockRing::cacheLineBytes
           == 0;
}

auto tFallbackSpans = test("RealtimeHandOff/fallbackSeesTheConfiguredSizes") = []
{
    auto wellFormedBlocks = 0;
    auto options = echoOptions();
    options.onMiss = HandOffMiss::Fallback;
    options.fallback = [&wellFormedBlocks](const HandOffBlock& block)
    {
        auto isAligned = startsOnACacheLine(block.input)
                         && startsOnACacheLine(block.parameters)
                         && startsOnACacheLine(block.output);

        if (echo(block) && isAligned)
            ++wellFormedBlocks;
    };

    auto handOff = RealtimeHandOff {options, neverReady};
    checkSpansArePaddedOrCut(handOff, HandOffResult::Missed);
    check(wellFormedBlocks == 3);
};

auto tFallbackInPlace = test("RealtimeHandOff/fallbackAnswersInPlace") = []
{
    auto options = answeringMissesAsTheWorkerWould(0);
    options.fallback = [](const HandOffBlock& block)
    {
        writeInt(block.output, 0);
        writeInt(block.output, intFrom(block.input) * intFrom(block.parameters));
    };

    auto handOff = RealtimeHandOff {options, neverReady};

    for (auto block = 1; block <= 10; ++block)
    {
        auto value = block;
        auto parameter = block + 2;
        auto result = handOff.exchange(
            bytesOf(value), bytesOf(parameter), writableBytesOf(value));

        check(result == HandOffResult::Missed);
        check(value == block * (block + 2));
    }
};
} // namespace RealtimeHandOffTests
