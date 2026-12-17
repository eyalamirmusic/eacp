#include "CpuCrossCheck.h"

// The one thing a reduction cannot rule out.
//
// FrameCompute/sharedMemoryGroupSums folds a tile in half per barrier, which
// says the memory is shared and the barrier orders it - but a tree reduction
// reads slots this thread's own half of the tile wrote, so a lane that read
// only itself would still fold to something. What is left to check is the flat
// case: every thread reads the lane **opposite** its own, so no thread reads
// anything it wrote. On per-thread scratch that comes back as the identity
// rather than as a reversal, which no amount of arithmetic can disguise.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CrossChecks;

namespace SharedMemoryTests
{
namespace
{
constexpr auto groupSize = ComputePass::threadGroupWidth;
constexpr auto groups = 5;
constexpr auto threadCount = groupSize * groups;

struct ExchangeKernel final : ComputeProgram
{
    ExchangeKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto lane = localId();
        auto scratch = shared<Float>(groupSize);

        write(scratch, lane, toFloat(id));
        barrier();

        // A kernel that barriers has no bounds guard, so the store is what
        // holds the tail of the last group inside the buffer. The dispatch is a
        // whole number of groups here, but writing it any other way would be
        // relying on that.
        auto opposite = scratch[(unsigned) (groupSize - 1) - lane];
        ifThen(id < gridCount(), [&] { write(output, id, opposite); });
    }

    Uniform<OutputBuffer> output;

    EACP_SHADER(output)
};
} // namespace

// Thread `lane` of a group comes back holding what thread `groupSize - 1 - lane`
// wrote.
auto tExchangeCrossesLanes = test("SharedMemory/everyThreadReadsAnotherLane") = []
{
    auto kernel = ExchangeKernel {};

    CrossCheck {kernel}
        .output(kernel.output, threadCount, 0.f)
        .agreeing()
        .run(threadCount,
             [&](const Readback& readback)
             {
                 const auto& values = readback.floats(kernel.output);
                 auto correct = 0;

                 for (auto i = 0; i < threadCount; ++i)
                 {
                     auto base = (i / groupSize) * groupSize;
                     auto expected =
                         (float) (base + groupSize - 1 - (i % groupSize));

                     if (values[i] == expected)
                         ++correct;
                 }

                 check(correct == threadCount, readback.name());

                 // And it is genuinely a reversal rather than the identity,
                 // which is what a kernel with unshared scratch would have
                 // produced.
                 check(values[0] != 0.f, readback.name());
             });
};

namespace
{
// Every thread stores its doubled input, and past the storage barrier reads
// what its neighbour in the group stored - a store of another thread, which
// only the barrier makes visible before the dispatch ends.
struct StorageExchangeKernel final : ComputeProgram
{
    StorageExchangeKernel() { compile(); }

    void define() override
    {
        auto id = threadId();

        write(stored, id, input[id] * 2.f);
        storageBarrier();

        auto neighbour = stored[id ^ 1u];
        ifThen(id < gridCount(), [&] { write(exchanged, id, neighbour); });
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> stored;
    Uniform<OutputBuffer> exchanged;

    EACP_SHADER(input, stored, exchanged)
};

// Every thread of a group reads the group's first staged element uniformly,
// and loops on it around a barrier - the shape WGSL accepts only from a
// uniform value.
struct UniformLoadKernel final : ComputeProgram
{
    UniformLoadKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto lane = localId();
        auto tile = shared<UInt>(groupSize);

        write(tile, lane, id / (unsigned) groupSize % 4u);
        barrier();

        auto rounds = workgroupUniformLoad(tile, 0u);
        auto round = var(0u);
        auto total = var(0.f);

        forLoop(
            round.get() < rounds,
            [&] { round += 1u; },
            [&]
            {
                barrier();
                total += 1.f;
            });

        ifThen(id < gridCount(), [&] { write(output, id, total.get()); });
    }

    Uniform<OutputBuffer> output;

    EACP_SHADER(output)
};

// The storage barrier and the uniform load inside a function: past the call
// every thread reads what its neighbour stored, and the group's first staged
// input, which settle loads uniformly.
struct BarrierFunctionKernel final : ComputeProgram
{
    BarrierFunctionKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto lane = localId();
        auto tile = shared<Float>(groupSize);

        auto settle =
            function<Float(Float)>("settle",
                                   [&](Float x)
                                   {
                                       storageBarrier();
                                       return x + workgroupUniformLoad(tile, 0u);
                                   });

        write(tile, lane, input[id]);
        write(stored, id, input[id] * 2.f);

        auto settled = settle(stored[id]);
        auto neighbour = stored[id ^ 1u];
        ifThen(id < gridCount(), [&] { write(output, id, settled + neighbour); });
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> stored;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, stored, output)
};
} // namespace

auto tStorageBarrierExchanges =
    test("SharedMemory/aStorageBarrierShowsTheGroupItsStores") = []
{
    auto kernel = StorageExchangeKernel {};
    auto input = Vector<float> {};

    for (auto i = 0; i < threadCount; ++i)
        input.add(0.5f + (float) i);

    CrossCheck {kernel}
        .input(kernel.input, input)
        .output(kernel.stored, threadCount, 0.f)
        .output(kernel.exchanged, threadCount, 0.f)
        .agreeing()
        .run(threadCount,
             [&](const Readback& readback)
             {
                 const auto& values = readback.floats(kernel.exchanged);
                 auto correct = 0;

                 for (auto i = 0; i < threadCount; ++i)
                     if (values[i] == input[i ^ 1] * 2.f)
                         ++correct;

                 check(correct == threadCount, readback.name());
             });
};

auto tUniformLoadBoundsALoop =
    test("SharedMemory/aUniformLoadBoundsALoopOfBarriers") = []
{
    auto kernel = UniformLoadKernel {};

    CrossCheck {kernel}
        .output(kernel.output, threadCount, -1.f)
        .agreeing()
        .run(threadCount,
             [&](const Readback& readback)
             {
                 const auto& values = readback.floats(kernel.output);
                 auto correct = 0;

                 for (auto i = 0; i < threadCount; ++i)
                     if (values[i] == (float) ((i / groupSize) % 4))
                         ++correct;

                 check(correct == threadCount, readback.name());
             });
};

auto tBarrierFunction = test("SharedMemory/aFunctionBarriersAndLoadsUniformly") = []
{
    auto kernel = BarrierFunctionKernel {};
    auto input = Vector<float> {};

    for (auto i = 0; i < threadCount; ++i)
        input.add(0.5f + (float) i);

    CrossCheck {kernel}
        .input(kernel.input, input)
        .output(kernel.stored, threadCount, 0.f)
        .output(kernel.output, threadCount, 0.f)
        .agreeing()
        .run(threadCount,
             [&](const Readback& readback)
             {
                 const auto& values = readback.floats(kernel.output);
                 auto correct = 0;

                 for (auto i = 0; i < threadCount; ++i)
                 {
                     auto first = input[i / groupSize * groupSize];
                     auto expected = input[i] * 2.f + first + input[i ^ 1] * 2.f;

                     if (values[i] == expected)
                         ++correct;
                 }

                 check(correct == threadCount, readback.name());
             });
};

namespace
{
// A kilobyte of tile, which every device eacp runs on has room for, beside a
// reduction whose scratch the emitter adds behind it.
constexpr auto tileElements = 256;

struct BudgetedKernel final : ComputeProgram
{
    BudgetedKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto lane = localId();
        auto tile = shared<Float>(tileElements);

        write(tile, lane, input[id]);
        barrier();

        auto total = groupSum(tile[lane]);
        ifThen(id < gridCount(), [&] { write(output, id, total); });
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};

// A tile of three-vectors, which is the one element type whose bytes and whose
// stride differ: MSL packs a float3 to twelve and an std430 block and a DXBC
// groupshared array give it sixteen.
struct WideElementKernel final : ComputeProgram
{
    WideElementKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto lane = localId();
        auto tile = shared<Float3>(tileElements);

        write(tile, lane, float3(input[id], input[id], input[id]));
        barrier();

        ifThen(id < gridCount(), [&] { write(output, id, tile[lane].x()); });
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};

// Just past the budget of the device it is built for, and no further. A
// megabyte would be past every budget too, but Metal's compiler does not refuse
// an array that size - MTLCompilerService crashes on it - and on CI's
// virtualised macOS runners, every SimdMatrix build that failed with a bare
// "Compilation failed" was running beside this case as it did. A few kilobytes
// over is refused cleanly, with both numbers named.
constexpr auto overBudgetSlackBytes = 4 * 1024;

struct OverBudgetKernel final : ComputeProgram
{
    explicit OverBudgetKernel(const Device& device)
        : elements((device.maxThreadgroupMemory() + overBudgetSlackBytes)
                   / (int) sizeof(float))
    {
        compile();
    }

    void define() override
    {
        auto id = threadId();
        auto lane = localId();
        auto tile = shared<Float>(elements);

        write(tile, lane, input[id]);
        barrier();

        ifThen(id < gridCount(), [&] { write(output, id, tile[lane]); });
    }

    int elements;
    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};
} // namespace

// What the device allows, which is the number a kernel author has had to carry
// in a comment until now.
auto tThreadgroupBudgetIsReported =
    test("SharedMemory/theDeviceReportsItsThreadgroupBudget") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    // Vulkan's spec floor, and so what a kernel may assume on any of the three.
    check(device.maxThreadgroupMemory() >= 16 * 1024);
};

// What a kernel spends: its own arrays plus the scratch the emitter adds for a
// reduction, counted in the same bytes the budget is in.
auto tKernelReportsWhatItDeclares =
    test("SharedMemory/aKernelReportsWhatItDeclares") = []
{
    auto expectedDiagnostics = TestSupport::ExpectedShaderDiagnostics {};

    auto& device = Device::shared();

    auto budgeted = BudgetedKernel {};

    auto tile = tileElements * (int) sizeof(float);
    auto scratch = ComputePass::threadGroupWidth * (int) sizeof(float);

    check(budgeted.threadgroupMemoryBytes() == tile + scratch);

    // A vector element is counted at the stride the backends that pad give it,
    // not at the twelve bytes MSL packs a three-vector to: the budget is what a
    // kernel is written against, and a kernel is written once.
    auto wide = WideElementKernel {};

    check(wide.threadgroupMemoryBytes() == tileElements * 16);

    if (!device.isValid())
        return;

    check(budgeted.fitsThreadgroupMemory(device));

    // And the overspend is answered before the backend is asked to make a
    // pipeline: prepare() names the two numbers in the log and then builds
    // anyway. What comes back is the backend's business and differs by
    // backend - Metal refuses the pipeline, lavapipe hands back one that would
    // misbehave at dispatch - so the log line, not the pipeline's validity, is
    // what this asserts by exercising it.
    auto over = OverBudgetKernel {device};

    check(over.threadgroupMemoryBytes() > device.maxThreadgroupMemory());
    check(!over.fitsThreadgroupMemory(device));

    over.prepare(device);
};
} // namespace SharedMemoryTests
