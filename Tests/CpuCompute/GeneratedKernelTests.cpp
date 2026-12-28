#include "Common.h"
#include "GeneratedKernels.h"
#include "InterpretedExecutor.h"

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <type_traits>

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
// integers, the ends of the integer ranges as floats, halves and their
// neighbours, the ends of the floats with a fraction, subnormals, infinities,
// quiet NaNs, multiples of pi, and arguments past which exponentials overflow,
// tanh is one and sin is less accurate.
constexpr auto interestingWords = std::array<std::uint32_t, 57> {
    0u,          1u,          2u,          7u,          31u,         32u,
    33u,         100u,        0x7fffffffu, 0x80000000u, 0x80000001u, 0xffffffffu,
    0xfffffffeu, 0x00400000u, 0x007fffffu, 0x00800000u, 0x3effffffu, 0x3f000000u,
    0x3f7fffffu, 0x3f800000u, 0xbf800000u, 0x3fc00000u, 0xbfc00000u, 0x40200000u,
    0xc0200000u, 0x4b000001u, 0xcb000001u, 0x4effffffu, 0x4f000000u, 0xcf000000u,
    0xcf000001u, 0x4f7fffffu, 0x4f800000u, 0x7f7fffffu, 0xff7fffffu, 0x7f800000u,
    0xff800000u, 0x7fc00000u, 0xffc00000u, 0x7fc12345u, 0xbf000000u, 0xbeffffffu,
    0x4affffffu, 0xcaffffffu, 0x4b000000u, 0xb3000000u, 0x3e800000u, 0x40000000u,
    0x40490fdbu, 0xbfc90fdbu, 0xc0400000u, 0x41180000u, 0x42b20000u, 0xc2d00000u,
    0x43000000u, 0x47c35000u, 0xc9742400u};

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

        if constexpr (requires { kernel.first; })
        {
            bindings.set(kernel.first, first);
            bindings.set(kernel.second, second);
        }

        bindOutputs(bindings, kernel, words);
        check(executor.dispatch(bindings, count));
        return words;
    }

    void checkMatches(int count, int outputLength)
    {
        auto expected = run(interpreted, count, outputLength);
        auto actual = run(native, count, outputLength);

        for (auto which = std::size_t {0}; which < expected.outputs.size(); ++which)
        {
            auto& a = actual.outputs[which];
            auto& b = expected.outputs[which];
            auto name = Strings::format("output {} ", which);

            check(expected.isArithmetic[which] ? sameWordsOrNaNs(a, b, name)
                                               : sameWords(a, b, name));
        }
    }

    void checkAllSizes(int elementsPerThread = 1)
    {
        constexpr auto tail = 20;
        constexpr auto pastInputs = pairCount + tail;

        for (auto count: {0,
                          1,
                          3,
                          4,
                          5,
                          7,
                          9,
                          15,
                          16,
                          17,
                          63,
                          64,
                          65,
                          127,
                          129,
                          1000,
                          pairCount})
            checkMatches(count, count * elementsPerThread + tail);

        checkMatches(pairCount, pairCount * elementsPerThread - 3);
        checkMatches(pastInputs, pastInputs * elementsPerThread);
    }

    BindOutputs bindOutputs;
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
        bindings.set(kernel.bounded, words.asArithmetic(0));
        bindings.set(kernel.greatest, words.asArithmetic(1));
        bindings.set(kernel.rounded, words.asArithmetic(2));
        bindings.set(kernel.combined, words.asArithmetic(3));
        bindings.set(kernel.negated, words.as<float>(4));
        bindings.set(kernel.foldable, words.asArithmetic(5));
    };

    makeGenerated<RoundingKernel>(bind).checkAllSizes();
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

namespace
{
template <int width>
void checkComponentwiseArithmetic()
{
    using Kernel = ComponentwiseArithmeticKernel<width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.sums, words.asArithmetic(0));
        bindings.set(kernel.differences, words.asArithmetic(1));
        bindings.set(kernel.products, words.asArithmetic(2));
        bindings.set(kernel.quotients, words.asArithmetic(3));
        bindings.set(kernel.negated, words.as<float>(4));
        bindings.set(kernel.combined, words.asArithmetic(5));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.kernel.gain = -0.3f;
    generated.checkAllSizes(width);
}

template <int width>
void checkComponentwiseMath()
{
    using Kernel = ComponentwiseMathKernel<width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.bounded, words.asArithmetic(0));
        bindings.set(kernel.greatest, words.asArithmetic(1));
        bindings.set(kernel.rounded, words.asArithmetic(2));
        bindings.set(kernel.mixed, words.asArithmetic(3));
        bindings.set(kernel.selected, words.as<float>(4));
        bindings.set(kernel.widened, words.asArithmetic(5));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.kernel.applyEach = 0.7f;
    generated.checkAllSizes(width);
}

template <int width>
void checkComponentwiseUnary()
{
    using Kernel = ComponentwiseUnaryKernel<width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.roots, words.asArithmetic(0));
        bindings.set(kernel.inverseRoots, words.asArithmetic(1));
        bindings.set(kernel.truncated, words.asArithmetic(2));
        bindings.set(kernel.rounded, words.asArithmetic(3));
        bindings.set(kernel.fractions, words.asArithmetic(4));
        bindings.set(kernel.signs, words.as<float>(5));
    };

    makeGenerated<Kernel>(bind).checkAllSizes(width);
}

// Beside the pairs in first and second, a third value that meets each value of
// either.
Vector<float> makeThirdOperands()
{
    auto third = Vector<float> {};

    for (auto a = 0; a < interestingCount; ++a)
    {
        for (auto b = 0; b < interestingCount; ++b)
        {
            auto which = (std::size_t) ((a + 7 * b) % interestingCount);
            third.add(std::bit_cast<float>(interestingWords[which]));
        }
    }

    return third;
}

template <int width>
void checkComponentwiseBounds()
{
    using Kernel = ComponentwiseBoundsKernel<width>;
    auto third = makeThirdOperands();

    auto bind = [&](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.third, third);
        bindings.set(kernel.clamped, words.asArithmetic(0));
        bindings.set(kernel.clampedToScalars, words.asArithmetic(1));
        bindings.set(kernel.clampedLiteral, words.asArithmetic(2));
        bindings.set(kernel.stepped, words.as<float>(3));
        bindings.set(kernel.steppedAtScalars, words.as<float>(4));
    };

    makeGenerated<Kernel>(bind).checkAllSizes(width);
}

// Zero everywhere if the multiply-add rounded its product first.
bool holdsRoundingErrors(const Words& words)
{
    return std::ranges::any_of(words,
                               [](std::uint32_t word)
                               {
                                   auto value = std::bit_cast<float>(word);
                                   return word != sentinelWord
                                          && std::isfinite(value) && value != 0.f;
                               });
}

template <int width>
void checkComponentwiseBlend()
{
    using Kernel = ComponentwiseBlendKernel<width>;
    constexpr auto roundingErrors = 4;
    auto third = makeThirdOperands();

    auto bind = [&](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.third, third);
        bindings.set(kernel.smoothed, words.asArithmetic(0));
        bindings.set(kernel.smoothedAtOneEdge, words.asArithmetic(1));
        bindings.set(kernel.smoothedLiteral, words.asArithmetic(2));
        bindings.set(kernel.fused, words.asArithmetic(3));
        bindings.set(kernel.roundingErrors, words.asArithmetic(roundingErrors));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.checkAllSizes(width);

    auto words = generated.run(generated.native, pairCount, pairCount * width);
    check(holdsRoundingErrors(words.outputs[roundingErrors]));
}

template <int width, bool inBranch = false>
void checkComponentwiseCircular()
{
    using Kernel = ComponentwiseCircularKernel<width, inBranch>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.sines, words.asArithmetic(0));
        bindings.set(kernel.cosines, words.asArithmetic(1));
        bindings.set(kernel.tangents, words.asArithmetic(2));
        bindings.set(kernel.arcSines, words.asArithmetic(3));
        bindings.set(kernel.arcCosines, words.asArithmetic(4));
        bindings.set(kernel.arcTangents, words.asArithmetic(5));
    };

    makeGenerated<Kernel>(bind).checkAllSizes(width);
}

template <int width, bool inBranch = false>
void checkComponentwiseHyperbolic()
{
    using Kernel = ComponentwiseHyperbolicKernel<width, inBranch>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.sines, words.asArithmetic(0));
        bindings.set(kernel.cosines, words.asArithmetic(1));
        bindings.set(kernel.tangents, words.asArithmetic(2));
        bindings.set(kernel.areaSines, words.asArithmetic(3));
        bindings.set(kernel.areaCosines, words.asArithmetic(4));
        bindings.set(kernel.areaTangents, words.asArithmetic(5));
    };

    makeGenerated<Kernel>(bind).checkAllSizes(width);
}

template <int width, bool inBranch = false>
void checkComponentwiseExponential()
{
    using Kernel = ComponentwiseExponentialKernel<width, inBranch>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.exponentials, words.asArithmetic(0));
        bindings.set(kernel.powersOfTwo, words.asArithmetic(1));
        bindings.set(kernel.logarithms, words.asArithmetic(2));
        bindings.set(kernel.binaryLogarithms, words.asArithmetic(3));
        bindings.set(kernel.decimalLogarithms, words.asArithmetic(4));
        bindings.set(kernel.saturated, words.asArithmetic(5));
    };

    makeGenerated<Kernel>(bind).checkAllSizes(width);
}

template <int width, bool inBranch = false>
void checkComponentwisePower()
{
    using Kernel = ComponentwisePowerKernel<width, inBranch>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.powers, words.asArithmetic(0));
        bindings.set(kernel.scalarPowers, words.asArithmetic(1));
        bindings.set(kernel.literalPowers, words.asArithmetic(2));
        bindings.set(kernel.angles, words.asArithmetic(3));
        bindings.set(kernel.scalarAngles, words.asArithmetic(4));
        bindings.set(kernel.maskedSums, words.asArithmetic(5));
    };

    makeGenerated<Kernel>(bind).checkAllSizes(width);
}
} // namespace

auto tVectorArithmetic = test("GeneratedKernel/vectorArithmeticMatches") = []
{
    checkComponentwiseArithmetic<2>();
    checkComponentwiseArithmetic<3>();
    checkComponentwiseArithmetic<4>();
};

auto tVectorMath = test("GeneratedKernel/vectorMathAndSelectsMatch") = []
{
    checkComponentwiseMath<2>();
    checkComponentwiseMath<3>();
    checkComponentwiseMath<4>();
};

auto tUnary = test("GeneratedKernel/rootsRoundingFractionsAndSignsMatch") = []
{
    checkComponentwiseUnary<1>();
    checkComponentwiseUnary<2>();
    checkComponentwiseUnary<3>();
    checkComponentwiseUnary<4>();
};

auto tBounds = test("GeneratedKernel/clampsAndStepsMatch") = []
{
    checkComponentwiseBounds<1>();
    checkComponentwiseBounds<2>();
    checkComponentwiseBounds<3>();
    checkComponentwiseBounds<4>();
};

auto tBlend = test("GeneratedKernel/smoothstepsAndFusedMultiplyAddsMatch") = []
{
    checkComponentwiseBlend<1>();
    checkComponentwiseBlend<2>();
    checkComponentwiseBlend<3>();
    checkComponentwiseBlend<4>();
};

auto tCircular = test("GeneratedKernel/circularFunctionsMatch") = []
{
    checkComponentwiseCircular<1>();
    checkComponentwiseCircular<2>();
    checkComponentwiseCircular<3>();
    checkComponentwiseCircular<4>();
};

auto tHyperbolic = test("GeneratedKernel/hyperbolicFunctionsMatch") = []
{
    checkComponentwiseHyperbolic<1>();
    checkComponentwiseHyperbolic<2>();
    checkComponentwiseHyperbolic<3>();
    checkComponentwiseHyperbolic<4>();
};

auto tExponential = test("GeneratedKernel/exponentialsAndLogarithmsMatch") = []
{
    checkComponentwiseExponential<1>();
    checkComponentwiseExponential<2>();
    checkComponentwiseExponential<3>();
    checkComponentwiseExponential<4>();
};

auto tPower = test("GeneratedKernel/powersAndAnglesMatch") = []
{
    checkComponentwisePower<1>();
    checkComponentwisePower<2>();
    checkComponentwisePower<3>();
    checkComponentwisePower<4>();
};

auto tBranchedMath = test("GeneratedKernel/everyMathFunctionInABranchMatches") = []
{
    constexpr auto inBranch = true;
    checkComponentwiseCircular<1, inBranch>();
    checkComponentwiseCircular<3, inBranch>();
    checkComponentwiseHyperbolic<1, inBranch>();
    checkComponentwiseHyperbolic<3, inBranch>();
    checkComponentwiseExponential<1, inBranch>();
    checkComponentwiseExponential<3, inBranch>();
    checkComponentwisePower<1, inBranch>();
    checkComponentwisePower<3, inBranch>();
};

namespace
{
constexpr auto largestSquareRoot = 1.8e19f;
constexpr auto subnormal = 1.0e-41f;
constexpr auto smallestSquareRoot = 1.0e-22f;

// Values between -1 and 1, where every fifth run of eight is scaled: to zero, to
// where its squares overflow or underflow, or to subnormals.
Vector<float> makeCoordinates(float step)
{
    constexpr auto runLength = 8;
    constexpr auto scales =
        std::array {0.f, largestSquareRoot, smallestSquareRoot, subnormal};

    auto values = Vector<float> {};

    for (auto i = 0; i < pairCount; ++i)
    {
        auto run = i / runLength;
        auto which = (std::size_t) (run / 5) % scales.size();
        auto scale = run % 5 == 4 ? scales[which] : 1.f;
        values.add(std::sin((float) i * step) * scale);
    }

    return values;
}

// Those of glass and water, either way through the surface, and none.
Vector<float> makeIndexRatios()
{
    constexpr auto ratios = std::array {0.667f, 1.5f, 1.f, 1.33f, 0.75f, 0.f, 2.4f};
    auto values = Vector<float> {};

    for (auto i = 0; i < pairCount; ++i)
        values.add(ratios[(std::size_t) i % ratios.size()]);

    return values;
}

template <typename AnyGenerated>
void useCoordinates(AnyGenerated& generated)
{
    generated.first = makeCoordinates(0.37f);
    generated.second = makeCoordinates(0.83f);
}

template <int width>
void checkGeometricMeasure()
{
    using Kernel = GeometricMeasureKernel<width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.dots, words.asArithmetic(0));
        bindings.set(kernel.lengths, words.asArithmetic(1));
        bindings.set(kernel.distances, words.asArithmetic(2));
        bindings.set(kernel.directions, words.asArithmetic(3));
        bindings.set(kernel.equalDirections, words.asArithmetic(4));
        bindings.set(kernel.maskedDirections, words.asArithmetic(5));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.kernel.dotProduct = 0.3f;
    generated.checkAllSizes(width);

    useCoordinates(generated);
    generated.checkAllSizes(width);
}

struct RefractionCounts
{
    int reflectedTotally = 0;
    int refracted = 0;
};

template <int width>
RefractionCounts countRefractions(const Words& words)
{
    auto counts = RefractionCounts {};

    for (auto thread = 0; thread < pairCount; ++thread)
    {
        auto isZero = true;
        auto isFinite = true;

        for (auto component = 0; component < width; ++component)
        {
            auto value = std::bit_cast<float>(words[thread * width + component]);
            isZero = isZero && value == 0.f;
            isFinite = isFinite && std::isfinite(value);
        }

        counts.reflectedTotally += isZero ? 1 : 0;
        counts.refracted += isFinite && !isZero ? 1 : 0;
    }

    return counts;
}

template <int width>
void checkGeometricTurn()
{
    using Kernel = GeometricTurnKernel<width>;
    constexpr auto refractedLiteral = 2;
    auto third = makeThirdOperands();

    auto bind = [&](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.third, third);
        bindings.set(kernel.reflected, words.asArithmetic(0));
        bindings.set(kernel.refracted, words.asArithmetic(1));
        bindings.set(kernel.refractedLiteral, words.asArithmetic(refractedLiteral));
        bindings.set(kernel.facing, words.asArithmetic(3));
        bindings.set(kernel.maskedTurns, words.asArithmetic(4));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.checkAllSizes(width);

    useCoordinates(generated);
    third = makeIndexRatios();
    generated.checkAllSizes(width);

    auto words = generated.run(generated.native, pairCount, pairCount * width);
    auto counts = countRefractions<width>(words.outputs[refractedLiteral]);
    check(counts.reflectedTotally > pairCount / 10);
    check(counts.refracted > pairCount / 10);
}
} // namespace

auto tGeometricMeasure =
    test("GeneratedKernel/dotsLengthsDistancesAndDirectionsMatch") = []
{
    checkGeometricMeasure<2>();
    checkGeometricMeasure<3>();
    checkGeometricMeasure<4>();
};

auto tGeometricTurn =
    test("GeneratedKernel/reflectionsRefractionsAndFacingsMatch") = []
{
    checkGeometricTurn<2>();
    checkGeometricTurn<3>();
    checkGeometricTurn<4>();
};

auto tGeometricCross = test("GeneratedKernel/crossProductsMatch") = []
{
    auto bind =
        [](Bindings& bindings, GeometricCrossKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.crossed, words.asArithmetic(0));
        bindings.set(kernel.crossedTwice, words.asArithmetic(1));
    };

    auto generated = makeGenerated<GeometricCrossKernel>(bind);
    generated.checkAllSizes(3);

    useCoordinates(generated);
    generated.checkAllSizes(3);
};

namespace
{
// Ties and overflows of narrowing to a half and to a bfloat16, the ends of a
// half's subnormals, NaNs of either sign that are not quiet, and the ends and
// ties of the normalized integers.
constexpr auto narrowingWords = std::array<std::uint32_t, 28> {
    0x477fe000u, 0x477fefffu, 0x477ff000u, 0xc77ff000u, 0x32ffffffu, 0x33000000u,
    0x33000001u, 0xb3000001u, 0x33c00000u, 0x387fc000u, 0x387fdfffu, 0x387fe000u,
    0x387fffffu, 0x38800000u, 0x3f801000u, 0x3f803000u, 0x3f808000u, 0x3f818000u,
    0x7f7f7fffu, 0x7f7f8000u, 0xff7f8000u, 0x7f800001u, 0xff800001u, 0x7fffffffu,
    0x3b008081u, 0x3c810204u, 0x3f7effffu, 0xbf7effffu};

// Those words, then words of every pattern, starting at a place in either that
// depends on `offset`.
Vector<float> makeNarrowingOperands(int offset)
{
    constexpr auto wordStep = std::uint32_t {0x9e3779b1u};
    auto values = Vector<float> {};

    for (auto i = 0; i < pairCount; ++i)
    {
        auto which = (std::size_t) (i + offset * (i / (int) narrowingWords.size()))
                     % narrowingWords.size();
        auto isEdge = i < (int) (narrowingWords.size() * narrowingWords.size());
        auto word = isEdge ? narrowingWords[which]
                           : (std::uint32_t) (i + offset * pairCount) * wordStep;
        values.add(std::bit_cast<float>(word));
    }

    return values;
}

template <typename AnyGenerated>
void checkInterestingAndNarrowing(AnyGenerated& generated, int elementsPerThread = 1)
{
    generated.checkAllSizes(elementsPerThread);

    generated.first = makeNarrowingOperands(0);
    generated.second = makeNarrowingOperands(1);
    generated.checkAllSizes(elementsPerThread);
}

template <int width>
void checkComponentwiseHelpers()
{
    using Kernel = ComponentwiseHelperKernel<width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.errors, words.asArithmetic(0));
        bindings.set(kernel.complementaryErrors, words.asArithmetic(1));
        bindings.set(kernel.quantized, words.as<float>(2));
        bindings.set(kernel.masked, words.asArithmetic(3));
    };

    auto generated = makeGenerated<Kernel>(bind);
    checkInterestingAndNarrowing(generated, width);
}

template <typename Integer>
void checkBitCounts()
{
    using Kernel = BitCountKernel<Integer>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.ones, words.as<std::uint32_t>(0));
        bindings.set(kernel.reversed, words.as<std::uint32_t>(1));
        bindings.set(kernel.leadingZeros, words.as<std::uint32_t>(2));
        bindings.set(kernel.trailingZeros, words.as<std::uint32_t>(3));
        bindings.set(kernel.leadingBits, words.as<std::uint32_t>(4));
        bindings.set(kernel.trailingBits, words.as<std::uint32_t>(5));
    };

    auto generated = makeGenerated<Kernel>(bind);
    checkInterestingAndNarrowing(generated);
}

template <typename Integer>
void checkBitFields()
{
    using Kernel = BitFieldKernel<Integer>;
    auto third = makeThirdOperands();

    auto bind = [&](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.third, third);
        bindings.set(kernel.extracted, words.as<std::uint32_t>(0));
        bindings.set(kernel.inserted, words.as<std::uint32_t>(1));
        bindings.set(kernel.literals, words.as<std::uint32_t>(2));
        bindings.set(kernel.masked, words.as<std::uint32_t>(3));
    };

    auto generated = makeGenerated<Kernel>(bind);

    for (auto count: {0u, 9u, 32u})
    {
        generated.kernel.bitFieldOf = count;
        generated.checkAllSizes();
    }
}
} // namespace

auto tComponentwiseHelpers =
    test("GeneratedKernel/errorFunctionsAndQuantizationMatch") = []
{
    checkComponentwiseHelpers<1>();
    checkComponentwiseHelpers<2>();
    checkComponentwiseHelpers<3>();
    checkComponentwiseHelpers<4>();
};

auto tBitCounts = test("GeneratedKernel/bitCountsAndReversalsMatch") = []
{
    checkBitCounts<UInt>();
    checkBitCounts<Int>();
};

auto tBitFields = test("GeneratedKernel/extractedAndInsertedBitsMatch") = []
{
    checkBitFields<UInt>();
    checkBitFields<Int>();
};

auto tPack = test("GeneratedKernel/packedValuesMatch") = []
{
    auto bind = [](Bindings& bindings, PackedValueKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.halves, words.as<std::uint32_t>(0));
        bindings.set(kernel.bfloats, words.as<std::uint32_t>(1));
        bindings.set(kernel.unormPairs, words.as<std::uint32_t>(2));
        bindings.set(kernel.snormPairs, words.as<std::uint32_t>(3));
        bindings.set(kernel.unormQuads, words.as<std::uint32_t>(4));
        bindings.set(kernel.snormQuads, words.as<std::uint32_t>(5));
    };

    auto generated = makeGenerated<PackedValueKernel>(bind);
    checkInterestingAndNarrowing(generated);
};

auto tUnpackPairs = test("GeneratedKernel/unpackedPairsMatch") = []
{
    auto bind = [](Bindings& bindings, UnpackPairsKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.halves, words.as<float>(0));
        bindings.set(kernel.bfloats, words.as<float>(1));
        bindings.set(kernel.unorms, words.as<float>(2));
        bindings.set(kernel.snorms, words.as<float>(3));
        bindings.set(kernel.masked, words.as<float>(4));
    };

    auto generated = makeGenerated<UnpackPairsKernel>(bind);
    generated.kernel.unpackEachLane = 0x7e01c400u;
    checkInterestingAndNarrowing(generated, 2);
};

auto tUnpackQuads = test("GeneratedKernel/unpackedQuadsMatch") = []
{
    auto bind = [](Bindings& bindings, UnpackQuadsKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.bytes, words.as<float>(0));
        bindings.set(kernel.unsignedBytes, words.as<float>(1));
        bindings.set(kernel.nibbles, words.as<float>(2));
        bindings.set(kernel.unsignedNibbles, words.as<float>(3));
        bindings.set(kernel.unorms, words.as<float>(4));
        bindings.set(kernel.snorms, words.as<float>(5));
    };

    auto generated = makeGenerated<UnpackQuadsKernel>(bind);
    checkInterestingAndNarrowing(generated, 4);
};

auto tNarrowRead = test("GeneratedKernel/narrowReadsAndThosePastTheEndMatch") = []
{
    auto bind = [](Bindings& bindings, NarrowReadKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.halves, words.as<float>(0));
        bindings.set(kernel.bfloats, words.asArithmetic(1));
        bindings.set(kernel.bytes, words.as<float>(2));
        bindings.set(kernel.unsignedBytes, words.as<float>(3));
        bindings.set(kernel.maskedReads, words.asArithmetic(4));
        bindings.set(kernel.maskedQuads, words.asArithmetic(5));
    };

    auto generated = makeGenerated<NarrowReadKernel>(bind);
    checkInterestingAndNarrowing(generated, 4);
};

namespace
{
template <typename Scalar>
using HostScalar = std::conditional_t<
    std::same_as<Scalar, Float>,
    float,
    std::conditional_t<std::same_as<Scalar, Int>, std::int32_t, std::uint32_t>>;

template <typename Integer, int width>
void checkIntegerVectorArithmetic()
{
    using Kernel = IntegerVectorArithmeticKernel<Integer, width>;
    using Host = HostScalar<Integer>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.arithmetic, words.as<Host>(0));
        bindings.set(kernel.bitwise, words.as<Host>(1));
        bindings.set(kernel.shifts, words.as<Host>(2));
        bindings.set(kernel.bounded, words.as<Host>(3));
        bindings.set(kernel.others, words.as<Host>(4));
        bindings.set(kernel.masked, words.as<Host>(5));
    };

    auto generated = makeGenerated<Kernel>(bind);

    for (auto operand: {0u, 3u, 0x80000001u})
    {
        generated.kernel.foldComponents = std::bit_cast<Host>(operand);
        generated.checkAllSizes(width);
    }
}

template <typename Scalar, int width>
void checkVectorComparison()
{
    using Kernel = VectorComparisonKernel<Scalar, width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.relations, words.as<std::int32_t>(0));
        bindings.set(kernel.reductions, words.as<std::int32_t>(1));
        bindings.set(kernel.masks, words.as<std::int32_t>(2));
        bindings.set(kernel.chosen, words.as<HostScalar<Scalar>>(3));
    };

    makeGenerated<Kernel>(bind).checkAllSizes();
}

template <int width>
void checkVectorConversion()
{
    using Kernel = VectorConversionKernel<width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.signeds, words.as<std::int32_t>(0));
        bindings.set(kernel.unsigneds, words.as<std::uint32_t>(1));
        bindings.set(kernel.fromSigned, words.as<float>(2));
        bindings.set(kernel.fromUnsigned, words.as<float>(3));
        bindings.set(kernel.reinterpreted, words.as<float>(4));
        bindings.set(kernel.masked, words.as<std::int32_t>(5));
    };

    makeGenerated<Kernel>(bind).checkAllSizes(width);
}

template <typename Integer, int width>
void checkVectorBits()
{
    using Kernel = VectorBitsKernel<Integer, width>;
    using Host = HostScalar<Integer>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.counts, words.as<Host>(0));
        bindings.set(kernel.reversed, words.as<Host>(1));
        bindings.set(kernel.leadingBits, words.as<Host>(2));
        bindings.set(kernel.trailingBits, words.as<Host>(3));
        bindings.set(kernel.extracted, words.as<Host>(4));
        bindings.set(kernel.inserted, words.as<Host>(5));
    };

    makeGenerated<Kernel>(bind).checkAllSizes(width);
}

template <typename Integer, int width>
void checkIntegerVectorMemory()
{
    using Kernel = IntegerVectorMemoryKernel<Integer, width>;
    using Host = HostScalar<Integer>;

    auto elements = Vector<Host> {};

    for (auto element = 0u; element < 200u; ++element)
        elements.add(std::bit_cast<Host>(0x7f800001u + element * 0x01234567u));

    auto bind = [&](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.elements, elements);
        bindings.set(kernel.everyLane, words.as<Host>(0));
        bindings.set(kernel.someLanes, words.as<Host>(1));
        bindings.set(kernel.readBack, words.as<Host>(2));
    };

    makeGenerated<Kernel>(bind).checkAllSizes(width);
}

constexpr auto interestingDivisors = std::array<std::uint32_t, 9> {0u,
                                                                   1u,
                                                                   3u,
                                                                   64u,
                                                                   0x7fffffffu,
                                                                   0x80000000u,
                                                                   0x80000001u,
                                                                   0xfffffff9u,
                                                                   0xffffffffu};

template <typename Integer, int width>
void checkIntegerDivision()
{
    using Kernel = IntegerDivisionKernel<Integer, width>;
    using Host = HostScalar<Integer>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.quotients, words.as<Host>(0));
        bindings.set(kernel.remainders, words.as<Host>(1));
        bindings.set(kernel.mixed, words.as<Host>(2));
        bindings.set(kernel.byUniform, words.as<Host>(3));
        bindings.set(kernel.byConstants, words.as<Host>(4));
        bindings.set(kernel.guarded, words.as<Host>(5));
    };

    auto generated = makeGenerated<Kernel>(bind);

    for (auto divisor: interestingDivisors)
    {
        generated.kernel.divisor = std::bit_cast<Host>(divisor);
        generated.checkAllSizes(width);
    }
}
} // namespace

auto tSignedDivision = test("GeneratedKernel/signedDivisionMatches") = []
{
    checkIntegerDivision<Int, 1>();
    checkIntegerDivision<Int, 2>();
    checkIntegerDivision<Int, 3>();
    checkIntegerDivision<Int, 4>();
};

auto tUnsignedDivision = test("GeneratedKernel/unsignedDivisionMatches") = []
{
    checkIntegerDivision<UInt, 1>();
    checkIntegerDivision<UInt, 2>();
    checkIntegerDivision<UInt, 3>();
    checkIntegerDivision<UInt, 4>();
};

auto tMixedSignDivision =
    test("GeneratedKernel/divisorsOfTheSameBitsKeepTheirSigns") = []
{
    auto bind =
        [](Bindings& bindings, MixedSignDivisionKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.unsigneds, words.as<std::uint32_t>(0));
        bindings.set(kernel.signeds, words.as<std::int32_t>(1));
    };

    auto generated = makeGenerated<MixedSignDivisionKernel>(bind);

    for (auto divisor: interestingDivisors)
    {
        generated.kernel.divisor = divisor;
        generated.kernel.signedDivisor = std::bit_cast<std::int32_t>(divisor);
        generated.checkAllSizes();
    }
};

auto tBoolEquality = test("GeneratedKernel/boolEqualityMatches") = []
{
    auto bind =
        [](Bindings& bindings, BoolEqualityKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.relations, words.as<std::int32_t>(0));
        bindings.set(kernel.masks, words.as<std::int32_t>(1));
        bindings.set(kernel.someLanes, words.as<float>(2));
    };

    makeGenerated<BoolEqualityKernel>(bind).checkAllSizes();
};

auto tSignedVectorArithmetic =
    test("GeneratedKernel/signedVectorArithmeticMatches") = []
{
    checkIntegerVectorArithmetic<Int, 2>();
    checkIntegerVectorArithmetic<Int, 3>();
    checkIntegerVectorArithmetic<Int, 4>();
};

auto tUnsignedVectorArithmetic =
    test("GeneratedKernel/unsignedVectorArithmeticMatches") = []
{
    checkIntegerVectorArithmetic<UInt, 2>();
    checkIntegerVectorArithmetic<UInt, 3>();
    checkIntegerVectorArithmetic<UInt, 4>();
};

auto tFloatVectorComparison =
    test("GeneratedKernel/floatVectorComparisonsAndMasksMatch") = []
{
    checkVectorComparison<Float, 2>();
    checkVectorComparison<Float, 3>();
    checkVectorComparison<Float, 4>();
};

auto tIntegerVectorComparison =
    test("GeneratedKernel/integerVectorComparisonsAndMasksMatch") = []
{
    checkVectorComparison<Int, 2>();
    checkVectorComparison<Int, 3>();
    checkVectorComparison<Int, 4>();
    checkVectorComparison<UInt, 2>();
    checkVectorComparison<UInt, 3>();
    checkVectorComparison<UInt, 4>();
};

auto tVectorConversion = test("GeneratedKernel/vectorConversionsMatch") = []
{
    checkVectorConversion<2>();
    checkVectorConversion<3>();
    checkVectorConversion<4>();
};

auto tVectorBits = test("GeneratedKernel/bitFunctionsOfVectorsMatch") = []
{
    checkVectorBits<Int, 2>();
    checkVectorBits<Int, 3>();
    checkVectorBits<Int, 4>();
    checkVectorBits<UInt, 2>();
    checkVectorBits<UInt, 3>();
    checkVectorBits<UInt, 4>();
};

auto tIntegerVectorMemory =
    test("GeneratedKernel/integerVectorReadsAndStoresMatch") = []
{
    checkIntegerVectorMemory<Int, 2>();
    checkIntegerVectorMemory<Int, 3>();
    checkIntegerVectorMemory<Int, 4>();
    checkIntegerVectorMemory<UInt, 2>();
    checkIntegerVectorMemory<UInt, 3>();
    checkIntegerVectorMemory<UInt, 4>();
};

auto tPackedBytes = test("GeneratedKernel/packedBytesMatch") = []
{
    auto bind = [](Bindings& bindings, PackedBytesKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.signedBytes, words.as<std::uint32_t>(0));
        bindings.set(kernel.unsignedBytes, words.as<std::uint32_t>(1));
        bindings.set(kernel.narrowed, words.as<std::uint32_t>(2));
    };

    makeGenerated<PackedBytesKernel>(bind).checkAllSizes();
};

auto tUniformLayout = test("GeneratedKernel/uniformsOfEveryWidthMatch") = []
{
    auto bind =
        [](Bindings& bindings, UniformLayoutKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.triples, words.asArithmetic(0));
        bindings.set(kernel.quads, words.asArithmetic(1));
        bindings.set(kernel.signeds, words.as<std::int32_t>(2));
        bindings.set(kernel.unsigneds, words.as<std::uint32_t>(3));
    };

    auto generated = makeGenerated<UniformLayoutKernel>(bind);
    auto& kernel = generated.kernel;
    kernel.gain = 1.5f;
    kernel.offset = {2.25f, -3.5f, 4.75f};
    kernel.bias = 5.125f;
    kernel.pair = {-6.5f, 7.25f};
    kernel.signedOne = -8;
    kernel.signedPair = {9, -10};
    kernel.quad = {11.5f, -12.5f, 13.5f, -14.5f};
    kernel.unsignedOne = 15u;
    kernel.unsignedTriple = {16u, 170u, 1800u};
    kernel.scale = 19.75f;
    kernel.signedQuad = {-20, 21, -22, 23};
    kernel.unsignedPair = {24u, 250u};
    kernel.signedTriple = {26, 27, -28};
    kernel.unsignedQuad = {0x20000001u, 0x40000002u, 0x80000004u, 0x10000008u};
    generated.checkAllSizes(4);
};

namespace
{
// No two elements alike, and of two magnitudes whose sums cancel.
template <typename Uniform>
void fillMatrixUniform(Uniform& uniform)
{
    constexpr float scales[] = {3.0e7f, 1.0f, -3.0e7f, -0.3f};

    for (auto element = 0; element < (int) uniform.value.size(); ++element)
        uniform.value[element] =
            scales[element % 4] * (1.0f + 0.37f * (float) element);
}

template <int columns, int rows>
void checkMatrixProduct()
{
    using Kernel = MatrixProductKernel<columns, rows>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.transformed, words.as<float>(0));
        bindings.set(kernel.projected, words.as<float>(1));
        bindings.set(kernel.products, words.as<float>(2));
        bindings.set(kernel.squares, words.as<float>(3));
        bindings.set(kernel.extremeProducts, words.asArithmetic(4));
    };

    auto generated = makeGenerated<Kernel>(bind);
    fillMatrixUniform(generated.kernel.transform);
    generated.checkAllSizes(16);
}

template <int columns, int rows>
void checkMatrixValue()
{
    using Kernel = MatrixValueKernel<columns, rows>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.sums, words.asArithmetic(0));
        bindings.set(kernel.scaled, words.asArithmetic(1));
        bindings.set(kernel.transposed, words.as<float>(2));
        bindings.set(kernel.picked, words.asArithmetic(3));
        bindings.set(kernel.assigned, words.as<float>(4));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.kernel.gain = 0.75f;
    fillMatrixUniform(generated.kernel.transform);
    generated.checkAllSizes(16);
}

template <int order>
void checkDeterminant()
{
    using Kernel = DeterminantKernel<order>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.cancelling, words.as<float>(0));
        bindings.set(kernel.extreme, words.asArithmetic(1));
        bindings.set(kernel.uniformScaled, words.asArithmetic(2));
        bindings.set(kernel.composed, words.asArithmetic(3));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.kernel.gain = 0.75f;
    fillMatrixUniform(generated.kernel.transform);
    generated.checkAllSizes();
}
} // namespace

auto tMatrixProducts = test("GeneratedKernel/productsOfEveryMatrixShapeMatch") = []
{
    checkMatrixProduct<2, 2>();
    checkMatrixProduct<2, 3>();
    checkMatrixProduct<2, 4>();
    checkMatrixProduct<3, 2>();
    checkMatrixProduct<3, 3>();
    checkMatrixProduct<3, 4>();
    checkMatrixProduct<4, 2>();
    checkMatrixProduct<4, 3>();
    checkMatrixProduct<4, 4>();
};

auto tMatrixValues =
    test("GeneratedKernel/arithmeticColumnsAndLocalsOfEveryMatrixShapeMatch") = []
{
    checkMatrixValue<2, 2>();
    checkMatrixValue<2, 3>();
    checkMatrixValue<2, 4>();
    checkMatrixValue<3, 2>();
    checkMatrixValue<3, 3>();
    checkMatrixValue<3, 4>();
    checkMatrixValue<4, 2>();
    checkMatrixValue<4, 3>();
    checkMatrixValue<4, 4>();
};

auto tDeterminants = test("GeneratedKernel/determinantsMatch") = []
{
    checkDeterminant<2>();
    checkDeterminant<3>();
    checkDeterminant<4>();
};

namespace
{
template <int width>
void checkChainedCalls()
{
    using Kernel = ChainedCallsKernel<width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.chained, words.asArithmetic(0));
        bindings.set(kernel.independent, words.asArithmetic(1));
        bindings.set(kernel.selected, words.asArithmetic(2));
        bindings.set(kernel.repeated, words.asArithmetic(3));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.kernel.gain = 0.75f;
    generated.checkAllSizes(width);
}
} // namespace

auto tChainedCalls =
    test("GeneratedKernel/mathCallsInAChainAndBesideEachOtherMatch") = []
{
    checkChainedCalls<1>();
    checkChainedCalls<2>();
    checkChainedCalls<3>();
    checkChainedCalls<4>();
};

auto tReassignedCalls =
    test("GeneratedKernel/localsReassignedBetweenMathCallsMatch") = []
{
    auto bind =
        [](Bindings& bindings, ReassignedCallsKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.sines, words.asArithmetic(0));
        bindings.set(kernel.reassigned, words.asArithmetic(1));
        bindings.set(kernel.someLanes, words.asArithmetic(2));
        bindings.set(kernel.looped, words.asArithmetic(3));
        bindings.set(kernel.steps, words.as<std::uint32_t>(4));
    };

    makeGenerated<ReassignedCallsKernel>(bind).checkAllSizes();
};

auto tNestedCalls = test("GeneratedKernel/mathCallsInABranchAndALoopMatch") = []
{
    auto bind = [](Bindings& bindings, NestedCallsKernel& kernel, OutputWords& words)
    { bindings.set(kernel.output, words.asArithmetic(0)); };

    makeGenerated<NestedCallsKernel>(bind).checkAllSizes();
};

namespace
{
template <int width>
void checkUniformLoopCalls()
{
    using Kernel = UniformLoopCallsKernel<width>;

    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.looped, words.asArithmetic(0));
        bindings.set(kernel.after, words.asArithmetic(1));
        bindings.set(kernel.steps, words.as<std::uint32_t>(2));
    };

    auto generated = makeGenerated<Kernel>(bind);
    generated.kernel.gain = 0.75f;

    for (auto stages: {0u, 1u, 2u, 5u})
    {
        generated.kernel.stages = stages;
        generated.checkAllSizes(width);
    }
}
} // namespace

auto tUniformLoopCalls =
    test("GeneratedKernel/mathCallsAroundALoopEveryLaneLeavesTogetherMatch") = []
{
    checkUniformLoopCalls<1>();
    checkUniformLoopCalls<3>();
};

auto tNestedLoopCalls = test("GeneratedKernel/mathCallsInNestedLoopsMatch") = []
{
    auto bind =
        [](Bindings& bindings, NestedLoopCallsKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.rows, words.asArithmetic(0));
        bindings.set(kernel.output, words.asArithmetic(1));
    };

    auto generated = makeGenerated<NestedLoopCallsKernel>(bind);

    for (auto columns: {0u, 3u})
    {
        generated.kernel.columns = columns;
        generated.checkAllSizes(NestedLoopCallsKernel::rowCount);
    }
};

auto tContinuingLoopCalls =
    test("GeneratedKernel/mathCallsInALoopsContinuingBlockMatch") = []
{
    auto bind =
        [](Bindings& bindings, ContinuingLoopCallsKernel& kernel, OutputWords& words)
    { bindings.set(kernel.output, words.asArithmetic(0)); };

    auto generated = makeGenerated<ContinuingLoopCallsKernel>(bind);

    for (auto limit: {1, 3, 8})
    {
        generated.kernel.limit = limit;
        generated.checkAllSizes();
    }
};

auto tInPlaceCalls = test("GeneratedKernel/mathCallsOnABufferInPlaceMatch") = []
{
    auto bind =
        [](Bindings& bindings, InPlaceCallsKernel& kernel, OutputWords& words)
    {
        bindings.set(kernel.samples, words.asArithmetic(0));
        bindings.set(kernel.output, words.asArithmetic(1));
    };

    makeGenerated<InPlaceCallsKernel>(bind).checkAllSizes();
};

namespace
{
template <typename Kernel>
auto makeGeneratedOnSamples()
{
    auto bind = [](Bindings& bindings, Kernel& kernel, OutputWords& words)
    {
        auto samples = words.asArithmetic(0);

        for (auto at = std::size_t {0}; at < samples.size(); ++at)
            samples[at] = std::bit_cast<float>(
                interestingWords[at * 5 % interestingWords.size()]);

        bindings.set(kernel.samples, samples);
    };

    return makeGenerated<Kernel>(bind);
}
} // namespace

auto tInPlaceSaturator =
    test("GeneratedKernel/mathCallsOnTheOnlyBufferInPlaceMatch") = []
{
    auto generated = makeGeneratedOnSamples<InPlaceSaturatorKernel>();
    generated.kernel.drive = 2.5f;
    generated.kernel.wetness = 0.7f;
    generated.kernel.gain = 0.8f;
    generated.checkAllSizes();
};

auto tOwnElementCalls =
    test("GeneratedKernel/readsOfAnElementBetweenItsStoresAndMathCallsMatch") = []
{
    auto generated = makeGeneratedOnSamples<OwnElementCallsKernel>();

    for (auto stages: {0u, 1u, 2u, 5u})
    {
        generated.kernel.stages = stages;
        generated.checkAllSizes();
    }
};

auto tNeighbourCalls =
    test("GeneratedKernel/mathCallsOnTheNextThreadsElementMatch") = []
{ makeGeneratedOnSamples<NeighbourCallsKernel>().checkAllSizes(); };
} // namespace GeneratedKernelTests
