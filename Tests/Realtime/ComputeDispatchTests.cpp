#include "Common.h"

#include <eacp/GPU/GPU.h>

#include <optional>
#include <string_view>
#include <thread>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace RealtimeTests
{
constexpr auto blockSize = 64;
constexpr auto warmUpBlocks = 4;
constexpr auto measuredBlocks = 64;
constexpr auto gain = 3.f;

struct GainKernel final : ComputeProgram
{
    GainKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * scale);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> scale;

    EACP_SHADER(input, output, scale)
};

using Block = Array<float, blockSize>;

struct GainProcessor
{
    explicit GainProcessor(Device& deviceToUse)
        : device(deviceToUse)
        , source(device.makeBuffer(sizeof(Block), BufferUsage::Storage))
        , destination(device.makeBuffer(sizeof(Block), BufferUsage::Storage))
    {
        kernel.input = source;
        kernel.output = destination;
        kernel.scale = gain;
        kernel.prepare(device);
    }

    void process(const Block& block)
    {
        source.updateUnordered(block.data(), sizeof(Block));
        auto commands = device.makeCommandBuffer();

        {
            auto pass = commands.beginCompute();
            pass.dispatch(kernel, blockSize);
        }

        commands.submit();

        while (!commands.isComplete())
            std::this_thread::yield();
    }

    Block output() const
    {
        auto block = Block {};
        destination.read(block.data(), sizeof(Block));
        return block;
    }

    Device& device;
    Buffer source;
    Buffer destination;
    GainKernel kernel;
};

inline Block rampFrom(int first)
{
    auto block = Block {};

    for (auto i = 0; i < blockSize; ++i)
        block[i] = (float) (first + i);

    return block;
}

auto tOrdinaryDispatchAllocates = test("Realtime/ordinaryDispatchAllocates") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto processor = GainProcessor {device};

    for (auto block = 0; block < warmUpBlocks; ++block)
        processor.process(rampFrom(block));

    auto violations = Violations {};
    auto countAfterBlock = Array<int, measuredBlocks> {};

    {
        auto probe = AllocationProbe {violations};

        for (auto block = 0; block < measuredBlocks; ++block)
        {
            processor.process(rampFrom(block));
            countAfterBlock[block] = violations.count;
        }
    }

    if (isTracing())
    {
        for (auto block = 0; block < measuredBlocks; ++block)
            Console::printError(Strings::format(
                "Violations up to block {}: {}", block, countAfterBlock[block]));

        Console::printError(
            Strings::format("Over {} blocks: {} caught, {} the executable's own",
                            measuredBlocks,
                            violations.count,
                            violations.ownCount));
    }

    check(violations.ownCount >= measuredBlocks);

    // Equal where the driver never allocates through operator new.
    check(violations.ownCount <= violations.count);

    auto expected = rampFrom(measuredBlocks - 1);

    for (auto& sample: expected)
        sample *= gain;

    check(processor.output() == expected);
};

struct PreparedGainProcessor
{
    explicit PreparedGainProcessor(Device& device)
        : ordinary(device)
        , prepared(device, ordinary.kernel, blockSize)
        , input(samplesOf<float>(prepared.inputBytes(ordinary.kernel.input)))
        , output(
              samplesOf<const float>(prepared.outputBytes(ordinary.kernel.output)))
    {
    }

    template <typename Sample, typename Byte>
    static Span<Sample> samplesOf(Span<Byte> bytes)
    {
        return {reinterpret_cast<Sample*>(bytes.data()),
                bytes.getSize() / sizeof(Sample)};
    }

    bool process(const Block& block, float scale)
    {
        input.copyFrom(block);
        ordinary.kernel.scale = scale;

        if (!prepared.submit())
            return false;

        while (!prepared.isComplete())
            std::this_thread::yield();

        return !prepared.failed() && isScaled(block, scale);
    }

    bool isScaled(const Block& block, float scale) const
    {
        for (auto i = 0; i < blockSize; ++i)
            if (output[i] != block[i] * scale)
                return false;

        return true;
    }

    GainProcessor ordinary;
    PreparedCompute prepared;
    Span<float> input;
    Span<const float> output;
};

template <typename ProcessBlock>
Violations violationsOver64Blocks(ProcessBlock&& processBlock)
{
    for (auto block = 0; block < warmUpBlocks; ++block)
        processBlock(block);

    auto violations = Violations {};

    {
        auto probe = AllocationProbe {violations};

        for (auto block = 0; block < measuredBlocks; ++block)
            processBlock(block);
    }

    return violations;
}

inline void printPerBlock(std::string_view path, const Violations& violations)
{
    const auto perBlock = [](int total) { return (float) total / measuredBlocks; };

    Console::printError(
        Strings::format("Per block, {}: {} caught, {} the executable's own",
                        path,
                        perBlock(violations.count),
                        perBlock(violations.ownCount)));
}

struct PathComparison
{
    int correctBlocks = 0;
    Violations prepared;
    Violations ordinary;
};

inline PathComparison comparePaths(Device& device)
{
    auto result = PathComparison {};
    auto processor = PreparedGainProcessor {device};

    if (!processor.prepared.isValid())
        return result;

    result.prepared = violationsOver64Blocks(
        [&](int block)
        {
            if (processor.process(rampFrom(block), (float) (block + 1)))
                ++result.correctBlocks;
        });

    result.ordinary = violationsOver64Blocks(
        [&](int block) { processor.ordinary.process(rampFrom(block)); });

    return result;
}

inline void checkOnlyPreparedIsAllocationFree(const PathComparison& paths)
{
    const auto& prepared = paths.prepared;
    const auto& ordinary = paths.ordinary;

    if (isTracing())
    {
        printPerBlock("prepared", prepared);
        printPerBlock("ordinary", ordinary);
    }

    check(paths.correctBlocks == warmUpBlocks + measuredBlocks);
    check(prepared.ownCount == 0);
    check(ordinary.ownCount > 0);
    check(prepared.count < ordinary.count);
}

auto tPreparedSubmissionIsOwnAllocationFree =
    test("Realtime/preparedSubmissionAllocatesNothingOfItsOwn") = []
{
    auto& device = Device::shared();

    if (PreparedCompute::isSupported(device))
        checkOnlyPreparedIsAllocationFree(comparePaths(device));
};

auto tPreparedSubmissionOnAWorkerIsOwnAllocationFree =
    test("Realtime/preparedSubmissionOnAWorkerAllocatesNothingOfItsOwn") = []
{
    auto paths = std::optional<PathComparison> {};

    auto worker = Threads::Thread(
        [&]
        {
            auto device = Device();

            if (PreparedCompute::isSupported(device))
                paths = comparePaths(device);
        });

    worker.join();

    if (paths)
        checkOnlyPreparedIsAllocationFree(*paths);
};
} // namespace RealtimeTests
