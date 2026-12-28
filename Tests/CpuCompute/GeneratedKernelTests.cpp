#include "BaselineExecutor.h"
#include "Common.h"
#include "GeneratedKernels.h"
#include "InterpretedExecutor.h"

#include <NanoTest/NanoTest.h>

#include <array>
#include <cstdint>
#include <limits>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

namespace GeneratedKernelTests
{

// The generated kernels against the interpreter, bit for bit but for the sign and
// payload of a NaN that arithmetic gives.

namespace
{
constexpr auto sentinelWord = std::uint32_t {0xdeadbeef};

// One of each range the operations treat apart: zeros, small and large
// integers, the ends of the integer ranges as floats, subnormals, infinities,
// quiet NaNs, multiples of pi, the ends of exp's and exp2's ranges, and small
// fractions and whole numbers of both signs.
constexpr auto interestingWords = std::array<std::uint32_t, 64> {
    0u,          1u,          2u,          7u,          31u,         32u,
    33u,         100u,        0x7fffffffu, 0x80000000u, 0x80000001u, 0xffffffffu,
    0xfffffffeu, 0x00400000u, 0x007fffffu, 0x00800000u, 0x3effffffu, 0x3f000000u,
    0x3f7fffffu, 0x3f800000u, 0xbf800000u, 0x3fc00000u, 0xbfc00000u, 0x40200000u,
    0xc0200000u, 0x4b000001u, 0xcb000001u, 0x4effffffu, 0x4f000000u, 0xcf000000u,
    0xcf000001u, 0x4f7fffffu, 0x4f800000u, 0x7f7fffffu, 0xff7fffffu, 0x7f800000u,
    0xff800000u, 0x7fc00000u, 0xffc00000u, 0x7fc12345u, 0x3fc90fdbu, 0xbfc90fdbu,
    0x40490fdbu, 0xc0490fdbu, 0x40c90fdbu, 0x47800000u, 0x7149f2cau, 0x42b17217u,
    0x42b17218u, 0xc2aeac50u, 0xc2b00000u, 0xc2cff1b5u, 0x42ffffffu, 0x43000000u,
    0xc2fc0000u, 0xc2fe0000u, 0x33800000u, 0xb3800000u, 0x3e99999au, 0xbe99999au,
    0x40000000u, 0xc0000000u, 0x40400000u, 0xc0400000u};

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

    // An output of float arithmetic, any of whose NaNs matches any other.
    std::span<float> asArithmetic(int which)
    {
        isArithmetic[(std::size_t) which] = true;
        return as<float>(which);
    }

    std::array<Words, 6> outputs;
    std::array<bool, 6> isArithmetic {};
};

template <typename Kernel, typename BindOutputs>
struct Generated
{
    explicit Generated(BindOutputs bindOutputsToUse)
        : bindOutputs(bindOutputsToUse)
    {
        check(!interpreted.usesNativeKernel());
        check(native.usesNativeKernel());
        check(baseline.usesNativeKernel());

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
        auto words = OutputWords {outputLength * wordsPerThread};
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

        checkSame(run(native, count, outputLength), expected, "widest");
        checkSame(run(baseline, count, outputLength), expected, "baseline");
    }

    void checkSame(const OutputWords& actual,
                   const OutputWords& expected,
                   std::string_view tier)
    {
        for (auto which = std::size_t {0}; which < expected.outputs.size(); ++which)
        {
            auto& a = actual.outputs[which];
            auto& b = expected.outputs[which];
            auto name = Strings::format("{} output {} ", tier, which);

            check(expected.isArithmetic[which] ? sameWordsOrNaNs(a, b, name)
                                               : sameWords(a, b, name));
        }
    }

    void checkAllSizes()
    {
        constexpr auto tail = 20;

        for (auto count: {0,
                          1,
                          3,
                          4,
                          5,
                          7,
                          8,
                          9,
                          15,
                          16,
                          17,
                          63,
                          64,
                          65,
                          127,
                          128,
                          129,
                          1000,
                          pairCount})
            checkMatches(count, count + tail);

        checkMatches(pairCount, pairCount - 3);
        checkMatches(pairCount + tail, pairCount + tail);
    }

    // The most a thread stores to one output.
    int wordsPerThread = 1;

    BindOutputs bindOutputs;
    Vector<float> first;
    Vector<float> second;
    Kernel kernel;
    InterpretedExecutor interpreted {kernel};
    Executor native {kernel};
    BaselineExecutor baseline {kernel};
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
        bindings.set(kernel.bounded, words.asArithmetic(0));
        bindings.set(kernel.greatest, words.asArithmetic(1));
        bindings.set(kernel.rounded, words.asArithmetic(2));
        bindings.set(kernel.combined, words.asArithmetic(3));
        bindings.set(kernel.negated, words.as<float>(4));
        bindings.set(kernel.foldable, words.asArithmetic(5));
    };

    makeGenerated<RoundingKernel>(bind).checkAllSizes();
};

auto tTrigonometry = test("GeneratedKernel/trigonometryMatches") = []
{
    auto bind =
        [](Bindings& bindings, TrigonometryKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.sines, words.as<float>(0));
        bindings.set(kernel.cosines, words.as<float>(1));
        bindings.set(kernel.tangents, words.as<float>(2));
        bindings.set(kernel.arctangents, words.as<float>(3));
        bindings.set(kernel.angles, words.as<float>(4));
        bindings.set(kernel.hyperbolicTangents, words.as<float>(5));
    };

    makeGenerated<TrigonometryKernel>(bind).checkAllSizes();
};

auto tExponential = test("GeneratedKernel/exponentialsAndLogarithmsMatch") = []
{
    auto bind = [](Bindings& bindings, ExponentialKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.exponentials, words.as<float>(0));
        bindings.set(kernel.powersOfTwo, words.as<float>(1));
        bindings.set(kernel.naturalLogs, words.as<float>(2));
        bindings.set(kernel.binaryLogs, words.as<float>(3));
        bindings.set(kernel.decimalLogs, words.as<float>(4));
        bindings.set(kernel.powers, words.as<float>(5));
    };

    makeGenerated<ExponentialKernel>(bind).checkAllSizes();
};

auto tShaping = test("GeneratedKernel/clampsSignsAndFractionsMatch") = []
{
    auto bind = [](Bindings& bindings, ShapingKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.clamped, words.asArithmetic(0));
        bindings.set(kernel.fractions, words.asArithmetic(1));
        bindings.set(kernel.signs, words.as<float>(2));
        bindings.set(kernel.steps, words.as<float>(3));
        bindings.set(kernel.truncated, words.as<float>(4));
        bindings.set(kernel.rounded, words.as<float>(5));
    };

    auto generated = makeGenerated<ShapingKernel>(bind);

    for (auto high: {1.0f, -0.0f, std::numeric_limits<float>::quiet_NaN()})
    {
        generated.kernel.clamp = high;
        generated.checkAllSizes();
    }
};

auto tComposite = test("GeneratedKernel/rootsAndCompositeFunctionsMatch") = []
{
    auto bind = [](Bindings& bindings, CompositeKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.roots, words.as<float>(0));
        bindings.set(kernel.inverseRoots, words.as<float>(1));
        bindings.set(kernel.saturated, words.as<float>(2));
        bindings.set(kernel.smoothed, words.asArithmetic(3));
        bindings.set(kernel.fused, words.asArithmetic(4));
        bindings.set(kernel.someLogs, words.asArithmetic(5));
    };

    auto generated = makeGenerated<CompositeKernel>(bind);

    for (auto amount: {0.3f, -2.5f, 0.0f, std::numeric_limits<float>::infinity()})
    {
        generated.kernel.amount = amount;
        generated.checkAllSizes();
    }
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
                     words.asArithmetic(0));
        bindings.set(kernel.thread, words.asArithmetic(1));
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
        bindings.set(kernel.some, words.asArithmetic(0));
        bindings.set(kernel.either, words.asArithmetic(1));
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
        bindings.set(kernel.floats, words.asArithmetic(0));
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
        bindings.set(kernel.someLanes, words.asArithmetic(1));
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
        bindings.set(kernel.mixed, words.asArithmetic(0));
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
        bindings.set(kernel.moved, words.asArithmetic(3));
        bindings.set(kernel.replaced, words.as<std::uint32_t>(4));
    };

    makeGenerated<ScatterKernel>(bind).checkAllSizes();
};

template <int Width>
void checkVectorArithmetic()
{
    using Kernel = VectorArithmeticKernel<Width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.arithmetic, words.asArithmetic(0));
        bindings.set(kernel.exact, words.as<float>(1));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.wordsPerThread = Kernel::results * Width;

    for (auto gain: {0.3f, -0.0f, std::numeric_limits<float>::infinity()})
    {
        generated.kernel.gain = gain;
        generated.checkAllSizes();
    }
}

auto tVectorArithmetic =
    test("GeneratedKernel/arithmeticOnVectorsAndWithScalarsMatches") = []
{
    checkVectorArithmetic<2>();
    checkVectorArithmetic<3>();
    checkVectorArithmetic<4>();
};

template <int Width>
void checkVectorMath()
{
    using Kernel = VectorMathKernel<Width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    { bindings.set(kernel.output, words.as<float>(0)); };

    auto generated = makeGenerated<Kernel>(bind);
    generated.wordsPerThread = Kernel::results * Width;
    generated.checkAllSizes();
}

auto tVectorMath = test("GeneratedKernel/mathFunctionsOfVectorsMatch") = []
{
    checkVectorMath<2>();
    checkVectorMath<3>();
    checkVectorMath<4>();
};

template <int Width>
void checkVectorGeometry()
{
    using Kernel = VectorGeometryKernel<Width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.scalars, words.asArithmetic(0));
        bindings.set(kernel.vectors, words.asArithmetic(1));
        bindings.set(kernel.exact, words.as<float>(2));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.wordsPerThread = Kernel::results * Width;

    for (auto gain: {0.3f, 1.5f, -0.0f, std::numeric_limits<float>::infinity()})
    {
        generated.kernel.gain = gain;
        generated.checkAllSizes();
    }
}

auto tVectorGeometry = test("GeneratedKernel/geometricFunctionsMatch") = []
{
    checkVectorGeometry<2>();
    checkVectorGeometry<3>();
    checkVectorGeometry<4>();
};

template <int Width>
void checkVectorIntegers()
{
    using Kernel = VectorIntegerKernel<Width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.integers, words.as<std::int32_t>(0));
        bindings.set(kernel.floats, words.as<float>(1));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.wordsPerThread = Kernel::results * Width;

    for (auto divisor: {0u, 7u, 0x80000001u})
    {
        generated.kernel.divisor = divisor;
        generated.checkAllSizes();
    }
}

auto tVectorIntegers =
    test("GeneratedKernel/integerVectorsAndTheirConversionsMatch") = []
{
    checkVectorIntegers<2>();
    checkVectorIntegers<3>();
    checkVectorIntegers<4>();
};

auto tVectorLocals =
    test("GeneratedKernel/arithmeticOnAssignedVectorLocalsMatches") = []
{
    auto bind =
        [](Bindings& bindings, VectorLocalsKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.positions, words.asArithmetic(0));
        bindings.set(kernel.velocities, words.asArithmetic(1));
        bindings.set(kernel.integers, words.as<std::int32_t>(2));
        bindings.set(kernel.smoothed, words.asArithmetic(3));
        bindings.set(kernel.some, words.asArithmetic(4));
    };

    auto generated = makeGenerated<VectorLocalsKernel>(bind);
    generated.wordsPerThread = 3;
    generated.kernel.gain = 0.75f;
    generated.kernel.theLowerEdgeOfTheSmoothedPartOfARange = -0.5f;
    generated.kernel.theUpperEdgeOfTheSmoothedPartOfARange = 2.5f;
    generated.checkAllSizes();
};

auto tUniformGeometry =
    test("GeneratedKernel/geometricFunctionsOfUniformsShareValuesAndMatch") = []
{
    auto bind =
        [](Bindings& bindings, UniformGeometryKernel& kernel, OutputWords& words)
    { bindings.set(kernel.output, words.asArithmetic(0)); };

    auto generated = makeGenerated<UniformGeometryKernel>(bind);
    generated.wordsPerThread = UniformGeometryKernel::results;
    generated.kernel.theLowerEdgeOfTheSmoothedPartOfARange = -0.5f;
    generated.kernel.theUpperEdgeOfTheSmoothedPartOfARange = 2.5f;

    for (auto gain: {0.3f, -0.0f, std::numeric_limits<float>::infinity()})
    {
        generated.kernel.gain = gain;
        generated.kernel.other = 0.7f - gain;
        generated.checkAllSizes();
    }
};

auto tDampedSine =
    test("GeneratedKernel/aValueOnBothSidesOfAnArrayFunctionMatches") = []
{
    auto kernel = DampedSineKernel {};
    auto interpreted = InterpretedExecutor {kernel};
    auto native = Executor {kernel};
    auto baseline = BaselineExecutor {kernel};
    check(native.usesNativeKernel());
    check(baseline.usesNativeKernel());

    auto as = Vector<float> {};
    auto bs = Vector<float> {};

    for (auto a: interestingWords)
    {
        for (auto b: interestingWords)
        {
            as.add(std::bit_cast<float>(a));
            bs.add(std::bit_cast<float>(b));
        }
    }

    auto run = [&](Executor& executor, int count)
    {
        auto words = OutputWords {count};
        auto bindings = Bindings {};
        bindings.set(kernel.as, as);
        bindings.set(kernel.bs, bs);
        bindings.set(kernel.output, words.as<float>(0));
        check(executor.dispatch(bindings, count));
        return words.outputs[0];
    };

    for (auto count: {1, 127, 128, 129, 1000, pairCount + 20})
    {
        auto expected = run(interpreted, count);
        check(sameWordsOrNaNs(run(native, count), expected, "widest"));
        check(sameWordsOrNaNs(run(baseline, count), expected, "baseline"));
    }
};

auto tStaged = test("GeneratedKernel/arrayFunctionsOfOthersResultsMatch") = []
{
    auto bind = [](Bindings& bindings, StagedKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.nested, words.as<float>(0));
        bindings.set(kernel.reused, words.asArithmetic(1));
        bindings.set(kernel.chosen, words.asArithmetic(2));
        bindings.set(kernel.unsigneds, words.as<std::uint32_t>(3));
        bindings.set(kernel.signeds, words.as<std::int32_t>(4));
        bindings.set(kernel.copied, words.as<float>(5));
    };

    makeGenerated<StagedKernel>(bind).checkAllSizes();
};

auto tTwoArgument = test("GeneratedKernel/arrayFunctionsOfTwoArgumentsMatch") = []
{
    auto bind = [](Bindings& bindings, TwoArgumentKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.ofValues, words.asArithmetic(0));
        bindings.set(kernel.ofResults, words.as<float>(1));
        bindings.set(kernel.ofUniforms, words.asArithmetic(2));
        bindings.set(kernel.blockLength, words.asArithmetic(3));
        bindings.set(kernel.activeThreads, words.asArithmetic(4));
        bindings.set(kernel.ofComponents, words.as<float>(5));
    };

    auto generated = makeGenerated<TwoArgumentKernel>(bind);
    generated.wordsPerThread = 3;
    generated.kernel.lane = 1.75f;

    for (auto count: {0.3f, -2.0f, std::numeric_limits<float>::infinity()})
    {
        generated.kernel.count = count;
        generated.checkAllSizes();
    }
};

auto tVectorStages =
    test("GeneratedKernel/vectorsOnBothSidesOfAnArrayFunctionMatch") = []
{
    auto bind =
        [](Bindings& bindings, VectorStagesKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.units, words.asArithmetic(0));
        bindings.set(kernel.turned, words.asArithmetic(1));
        bindings.set(kernel.crossed, words.asArithmetic(2));
        bindings.set(kernel.lengths, words.asArithmetic(3));
    };

    auto generated = makeGenerated<VectorStagesKernel>(bind);
    generated.wordsPerThread = 3;
    generated.kernel.gain = 0.75f;
    generated.checkAllSizes();
};

template <typename Kernel>
void checkStateKernel()
{
    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.state, words.asArithmetic(0));
        bindings.set(kernel.output, words.asArithmetic(1));
    };

    makeGenerated<Kernel>(bind).checkAllSizes();
}

auto tInPlace =
    test("GeneratedKernel/arrayFunctionsOfAnElementTheKernelStoresToMatch") = []
{
    checkStateKernel<InPlaceKernel>();
    checkStateKernel<ReadBackKernel>();
};

auto tSharedOutput = test("GeneratedKernel/oneBufferBoundToTwoOutputsMatches") = []
{
    auto bind =
        [](Bindings& bindings, SharedOutputKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.state, words.asArithmetic(0));
        bindings.set(kernel.stored, words.asArithmetic(0));
        bindings.set(kernel.output, words.asArithmetic(1));
    };

    makeGenerated<SharedOutputKernel>(bind).checkAllSizes();
};
} // namespace GeneratedKernelTests
