#include "Common.h"
#include "GeneratedKernels.h"
#include "InterpretedExecutor.h"

#include <NanoTest/NanoTest.h>

#include <array>
#include <cstdint>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

namespace GeneratedKernelTests
{

// The generated kernels against the interpreter, bit for bit.

namespace
{
constexpr auto sentinelWord = std::uint32_t {0xdeadbeef};

// One of each range the operations treat apart: zeros, small and large
// integers, the ends of the integer ranges as floats, subnormals, infinities
// and quiet NaNs.
constexpr auto interestingWords = std::array<std::uint32_t, 40> {
    0u,          1u,          2u,          7u,          31u,         32u,
    33u,         100u,        0x7fffffffu, 0x80000000u, 0x80000001u, 0xffffffffu,
    0xfffffffeu, 0x00400000u, 0x007fffffu, 0x00800000u, 0x3effffffu, 0x3f000000u,
    0x3f7fffffu, 0x3f800000u, 0xbf800000u, 0x3fc00000u, 0xbfc00000u, 0x40200000u,
    0xc0200000u, 0x4b000001u, 0xcb000001u, 0x4effffffu, 0x4f000000u, 0xcf000000u,
    0xcf000001u, 0x4f7fffffu, 0x4f800000u, 0x7f7fffffu, 0xff7fffffu, 0x7f800000u,
    0xff800000u, 0x7fc00000u, 0xffc00000u, 0x7fc12345u};

constexpr auto interestingCount = (int) interestingWords.size();
constexpr auto pairCount = interestingCount * interestingCount;

struct OutputWords
{
    explicit OutputWords(int count)
    {
        for (auto& output: outputs)
            output.resize(count, sentinelWord);
    }

    template <typename T>
    std::span<T> as(int which)
    {
        auto& output = outputs[(std::size_t) which];
        return {static_cast<T*>(static_cast<void*>(output.data())),
                (std::size_t) output.size()};
    }

    std::array<Words, 6> outputs;
};

Words withOneNaN(const Words& words)
{
    constexpr auto quietNaN = 0x7fc00000u;

    return EA::Vectors::transform(words,
                                  [](std::uint32_t word)
                                  {
                                      auto magnitude = word & 0x7fffffffu;
                                      return magnitude > 0x7f800000u ? quietNaN
                                                                     : word;
                                  });
}

template <typename Kernel, typename BindOutputs>
struct Generated
{
    explicit Generated(BindOutputs bindOutputsToUse)
        : bindOutputs(bindOutputsToUse)
    {
        check(!interpreted.usesNativeKernel());
        check(native.usesNativeKernel());

        for (auto a: interestingWords)
        {
            for (auto b: interestingWords)
            {
                first.add(std::bit_cast<float>(a));
                second.add(std::bit_cast<float>(b));
            }
        }
    }

    OutputWords run(Executor& executor, int count, int outputLength)
    {
        auto words = OutputWords {outputLength};
        auto bindings = Bindings {};
        bindings.set(kernel.first, first);
        bindings.set(kernel.second, second);
        bindOutputs(bindings, kernel, words);
        check(executor.dispatch(bindings, count));
        return words;
    }

    void checkMatches(int count, int outputLength)
    {
        auto expected = run(interpreted, count, outputLength);
        auto actual = run(native, count, outputLength);

        for (auto which = 0; which < (int) expected.outputs.size(); ++which)
        {
            auto& a = actual.outputs[(std::size_t) which];
            auto& b = expected.outputs[(std::size_t) which];

            if (which == outputOfAnyNaN)
            {
                a = withOneNaN(a);
                b = withOneNaN(b);
            }

            check(sameWords(a, b, Strings::format("output {} ", which)));
        }
    }

    void checkAllSizes()
    {
        constexpr auto tail = 20;

        for (auto count:
             {0, 1, 3, 4, 5, 7, 9, 15, 16, 17, 63, 64, 65, 1000, pairCount})
            checkMatches(count, count + tail);

        checkMatches(pairCount, pairCount - 3);
        checkMatches(pairCount + tail, pairCount + tail);
    }

    BindOutputs bindOutputs;
    int outputOfAnyNaN = -1;
    Vector<float> first;
    Vector<float> second;
    Kernel kernel;
    InterpretedExecutor interpreted {kernel};
    Executor native {kernel};
};

template <typename Kernel, typename BindOutputs>
auto makeGenerated(BindOutputs bindOutputs)
{
    return Generated<Kernel, BindOutputs> {bindOutputs};
}
} // namespace

auto tUnsigned = test("GeneratedKernel/unsignedArithmeticMatches") = []
{
    auto bind = [](Bindings& bindings, UnsignedKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.arithmetic, words.as<std::uint32_t>(0));
        bindings.set(kernel.bitwise, words.as<std::uint32_t>(1));
        bindings.set(kernel.shifts, words.as<std::uint32_t>(2));
        bindings.set(kernel.divisions, words.as<std::uint32_t>(3));
        bindings.set(kernel.bounded, words.as<std::uint32_t>(4));
    };

    auto generated = makeGenerated<UnsignedKernel>(bind);

    for (auto divisor: {0u, 1u, 3u, 64u, 0x80000001u, 0xffffffffu})
    {
        generated.kernel.divisor = divisor;
        generated.checkAllSizes();
    }
};

auto tSigned = test("GeneratedKernel/signedArithmeticMatches") = []
{
    auto bind = [](Bindings& bindings, SignedKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.arithmetic, words.as<std::int32_t>(0));
        bindings.set(kernel.bitwise, words.as<std::int32_t>(1));
        bindings.set(kernel.shifts, words.as<std::int32_t>(2));
        bindings.set(kernel.bounded, words.as<std::int32_t>(3));
    };

    auto generated = makeGenerated<SignedKernel>(bind);
    generated.kernel.offset = -12345;
    generated.checkAllSizes();
};

auto tSelection = test("GeneratedKernel/comparisonsAndSelectsMatch") = []
{
    auto bind = [](Bindings& bindings, SelectionKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.floats, words.as<float>(0));
        bindings.set(kernel.floatEquals, words.as<float>(1));
        bindings.set(kernel.unsigneds, words.as<std::uint32_t>(2));
        bindings.set(kernel.signeds, words.as<std::int32_t>(3));
    };

    auto generated = makeGenerated<SelectionKernel>(bind);
    generated.kernel.limit = 1.5f;
    generated.checkAllSizes();
};

auto tRounding = test("GeneratedKernel/minimaAndRoundingMatch") = []
{
    auto bind = [](Bindings& bindings, RoundingKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.bounded, words.as<float>(0));
        bindings.set(kernel.greatest, words.as<float>(1));
        bindings.set(kernel.rounded, words.as<float>(2));
        bindings.set(kernel.combined, words.as<float>(3));
        bindings.set(kernel.negated, words.as<float>(4));
        bindings.set(kernel.foldable, words.as<float>(5));
    };

    auto generated = makeGenerated<RoundingKernel>(bind);
    generated.outputOfAnyNaN = 5;
    generated.checkAllSizes();
};

auto tConversion = test("GeneratedKernel/conversionsMatch") = []
{
    auto bind = [](Bindings& bindings, ConversionKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.signeds, words.as<std::int32_t>(0));
        bindings.set(kernel.unsigneds, words.as<std::uint32_t>(1));
        bindings.set(kernel.fromSigned, words.as<float>(2));
        bindings.set(kernel.fromUnsigned, words.as<float>(3));
        bindings.set(kernel.reinterpreted, words.as<float>(4));
    };

    makeGenerated<ConversionKernel>(bind).checkAllSizes();
};

auto tNaming = test("GeneratedKernel/anOutputReadBetweenItsStoresMatches") = []
{
    auto bind = [](Bindings& bindings, NamingKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.theOutputThisKernelReadsBackBetweenItsTwoStores,
                     words.as<float>(0));
        bindings.set(kernel.thread, words.as<float>(1));
    };

    auto generated = makeGenerated<NamingKernel>(bind);
    generated.kernel.threads = 0.75f;
    generated.kernel.select = -0.25f;
    generated.kernel.theAmountOfTheSecondInputInTheOutputOfThisKernel = 0.3f;
    generated.checkAllSizes();
};

auto tBranching = test("GeneratedKernel/branchesAndMaskedStoresMatch") = []
{
    auto bind = [](Bindings& bindings, BranchingKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.some, words.as<float>(0));
        bindings.set(kernel.either, words.as<float>(1));
        bindings.set(kernel.nested, words.as<std::uint32_t>(2));
        bindings.set(kernel.once, words.as<std::uint32_t>(3));
        bindings.set(kernel.uniform, words.as<std::uint32_t>(4));
    };

    auto generated = makeGenerated<BranchingKernel>(bind);
    generated.kernel.limit = 0.5f;

    for (auto mode: {0u, 1u, 3u})
    {
        generated.kernel.mode = mode;
        generated.checkAllSizes();
    }
};

auto tLooping = test("GeneratedKernel/loopsOfUnevenLengthsMatch") = []
{
    auto bind = [](Bindings& bindings, LoopingKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.simple, words.as<std::uint32_t>(0));
        bindings.set(kernel.nested, words.as<std::int32_t>(1));
        bindings.set(kernel.partial, words.as<std::int32_t>(2));
    };

    makeGenerated<LoopingKernel>(bind).checkAllSizes();
};

auto tJumping = test("GeneratedKernel/breaksContinuesAndReturnsMatch") = []
{
    auto bind = [](Bindings& bindings, JumpingKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.totals, words.as<std::uint32_t>(0));
        bindings.set(kernel.steps, words.as<std::uint32_t>(1));
        bindings.set(kernel.continued, words.as<std::uint32_t>(2));
        bindings.set(kernel.reached, words.as<std::uint32_t>(3));
        bindings.set(kernel.finished, words.as<std::uint32_t>(4));
        bindings.set(kernel.endless, words.as<std::uint32_t>(5));
    };

    makeGenerated<JumpingKernel>(bind).checkAllSizes();
};

auto tUniformJumps = test("GeneratedKernel/jumpsTheWholeLoopTakesMatch") = []
{
    auto bind =
        [](Bindings& bindings, UniformJumpsKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.split, words.as<std::uint32_t>(0));
        bindings.set(kernel.joined, words.as<std::uint32_t>(1));
        bindings.set(kernel.last, words.as<std::uint32_t>(2));
    };

    auto generated = makeGenerated<UniformJumpsKernel>(bind);

    for (auto mode: {0u, 1u, 2u, 3u, 4u, 5u, 6u})
    {
        generated.kernel.mode = mode;
        generated.checkAllSizes();
    }
};

auto tRemembering = test("GeneratedKernel/valuesOfReassignedLocalsMatch") = []
{
    auto bind = [](Bindings& bindings, RememberingKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.floats, words.as<float>(0));
        bindings.set(kernel.late, words.as<float>(1));
        bindings.set(kernel.signeds, words.as<std::int32_t>(2));
        bindings.set(kernel.swaps, words.as<std::uint32_t>(3));
        bindings.set(kernel.unsigneds, words.as<std::uint32_t>(4));
    };

    makeGenerated<RememberingKernel>(bind).checkAllSizes();
};

auto tRepeating = test("GeneratedKernel/repeatedExpressionsOfALocalMatch") = []
{
    auto bind = [](Bindings& bindings, RepeatingKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.before, words.as<std::uint32_t>(0));
        bindings.set(kernel.after, words.as<std::uint32_t>(1));
    };

    makeGenerated<RepeatingKernel>(bind).checkAllSizes();
};

auto tReading = test("GeneratedKernel/readsOfEachTypeAndPastTheEndMatch") = []
{
    auto counts = Words {};
    auto offsets = Vector<std::int32_t> {};

    for (auto element = 0; element < 200; ++element)
    {
        counts.add(0x7f800001u + (std::uint32_t) element * 3u);
        offsets.add(-1234567 * element);
    }

    auto bind = [&](Bindings& bindings, ReadingKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.counts, counts);
        bindings.set(kernel.offsets, offsets);
        bindings.set(kernel.everyLane, words.as<std::uint32_t>(0));
        bindings.set(kernel.someLanes, words.as<float>(1));
        bindings.set(kernel.signeds, words.as<std::int32_t>(2));
        bindings.set(kernel.ends, words.as<std::uint32_t>(3));
    };

    makeGenerated<ReadingKernel>(bind).checkAllSizes();
};

auto tAtomic = test("GeneratedKernel/atomicsAndTheirResultsMatch") = []
{
    auto bind = [](Bindings& bindings, AtomicKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.sums, words.as<std::uint32_t>(0));
        bindings.set(kernel.toggles, words.as<std::uint32_t>(1));
        bindings.set(kernel.differences, words.as<std::int32_t>(2));
        bindings.set(kernel.combined, words.as<std::uint32_t>(3));
        bindings.set(kernel.latest, words.as<std::uint32_t>(4));
        bindings.set(kernel.before, words.as<std::uint32_t>(5));
    };

    makeGenerated<AtomicKernel>(bind).checkAllSizes();
};

auto tAtomicLoad = test("GeneratedKernel/atomicLoadsAndStoresMatch") = []
{
    auto counts = Words {};
    auto offsets = Vector<std::int32_t> {};

    for (auto element = 0; element < 200; ++element)
    {
        counts.add(0x7f800001u + (std::uint32_t) element * 3u);
        offsets.add(-1234567 * element);
    }

    auto bind = [&](Bindings& bindings, AtomicLoadKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.counts, counts);
        bindings.set(kernel.offsets, offsets);
        bindings.set(kernel.everyLane, words.as<std::uint32_t>(0));
        bindings.set(kernel.someLanes, words.as<std::int32_t>(1));
        bindings.set(kernel.copies, words.as<std::uint32_t>(2));
    };

    makeGenerated<AtomicLoadKernel>(bind).checkAllSizes();
};

auto tVector = test("GeneratedKernel/vectorsTheirLocalsAndTheirStoresMatch") = []
{
    auto bind = [](Bindings& bindings, VectorKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.mixed, words.as<float>(0));
        bindings.set(kernel.quads, words.as<float>(1));
        bindings.set(kernel.pairs, words.as<float>(2));
        bindings.set(kernel.someQuads, words.as<float>(3));
        bindings.set(kernel.someTriples, words.as<float>(4));
    };

    auto generated = makeGenerated<VectorKernel>(bind);
    generated.kernel.gain = 0.75f;
    generated.checkAllSizes();
};

auto tScatter = test("GeneratedKernel/scatteredStoresAndTheirReadsMatch") = []
{
    auto bind = [](Bindings& bindings, ScatterKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.everyLane, words.as<float>(0));
        bindings.set(kernel.few, words.as<std::int32_t>(1));
        bindings.set(kernel.someLanes, words.as<std::uint32_t>(2));
        bindings.set(kernel.moved, words.as<float>(3));
        bindings.set(kernel.replaced, words.as<std::uint32_t>(4));
    };

    makeGenerated<ScatterKernel>(bind).checkAllSizes();
};
} // namespace GeneratedKernelTests
