#include "BaselineExecutor.h"
#include "Common.h"
#include "InterpretedExecutor.h"
#include "NativeCrossfade.h"
#include "NativeSmooth.h"
#include "StreamKernels.h"

#include <NanoTest/NanoTest.h>

#include <array>
#include <cstdint>
#include <limits>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

namespace NativeKernelTests
{

// The native kernels, hand-written and generated, against the interpreter, bit
// for bit but for the sign and payload of a NaN.

namespace
{
constexpr auto sentinel = -7.f;
constexpr auto tailLength = 70;

Vector<float> toneLike(int count, float step)
{
    auto values = Vector<float> {};

    for (auto i = 0; i < count; ++i)
        values.add((float) (i % 997 - 498) * step);

    return values;
}

template <typename Kernel>
struct Comparison
{
    explicit Comparison(NativeKernel handWrittenFunction)
    {
        handWritten.setNativeKernel(handWrittenFunction);
        check(!interpreted.usesNativeKernel());
#if EACP_GENERATED_KERNELS
        check(generated.usesNativeKernel());
        check(baseline.usesNativeKernel());
#endif
    }

    virtual ~Comparison() = default;

    // Calls body(executor) for the hand-written kernel and each generated tier.
    template <typename Body>
    void forEachNative(const Body& body)
    {
        body(handWritten);
#if EACP_GENERATED_KERNELS
        body(generated);
        body(baseline);
#endif
    }

    virtual Bindings bindingsTo(Vector<float>& output) = 0;

    Vector<float> run(Executor& executor, int count, int outputLength)
    {
        auto output = makeFloats(outputLength, sentinel);
        check(executor.dispatch(bindingsTo(output), count));
        return output;
    }

    // Returns the interpreter's output, once every native kernel's matches it.
    Vector<float> runAll(int count, int outputLength)
    {
        auto expected = run(interpreted, count, outputLength);

        forEachNative(
            [&](Executor& native)
            {
                auto output = run(native, count, outputLength);
                check(sameWordsOrNaNs(bitsOf(output), bitsOf(expected)));
            });

        return expected;
    }

    void checkSplitMatches(Executor& native,
                           const Vector<float>& whole,
                           int count,
                           int parts)
    {
        auto output = makeFloats(whole.size(), sentinel);
        auto bindings = bindingsTo(output);
        auto prepared = native.prepareDispatch(bindings, count);
        auto ranges = evenRanges(prepared.groupCount(), parts);

        check(runOnThreads(native, prepared, ranges));
        check(sameWords(bitsOf(output), bitsOf(whole)));
    }

    void checkSplitsMatch(const Vector<float>& whole, int count)
    {
        for (auto parts: {2, 3, 16})
            forEachNative([&](Executor& native)
                          { checkSplitMatches(native, whole, count, parts); });
    }

    Kernel kernel;
    InterpretedExecutor interpreted {kernel};
    Executor handWritten {kernel};
    Executor generated {kernel};
    BaselineExecutor baseline {kernel};
};

struct Crossfade final : Comparison<CrossfadeKernel>
{
    Crossfade()
        : Comparison(nativeCrossfade)
    {
        kernel.blend = 0.3f;
        kernel.gain = 0.8f;
    }

    Bindings bindingsTo(Vector<float>& output) override
    {
        auto bindings = Bindings {};
        bindings.set(kernel.toneA, toneA);
        bindings.set(kernel.toneB, toneB);
        bindings.set(kernel.output, output);
        return bindings;
    }

    Vector<float> toneA;
    Vector<float> toneB;
};

struct Smooth final : Comparison<SmoothKernel>
{
    Smooth()
        : Comparison(nativeSmooth)
    {
    }

    Bindings bindingsTo(Vector<float>& output) override
    {
        auto bindings = Bindings {};
        bindings.set(kernel.input, input);
        bindings.set(kernel.output, output);
        return bindings;
    }

    Vector<float> input;
};

bool isSentinelFrom(const Vector<float>& values, int first)
{
    for (auto i = first; i < values.size(); ++i)
        if (values[i] != sentinel)
            return false;

    return true;
}
} // namespace

auto tSizes = test("NativeKernel/everySizeMatchesTheInterpreter") = []
{
    auto crossfade = Crossfade {};

    // One either side of 4, 8 and 16 lanes, and of a 64-thread group.
    for (auto count:
         {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 63, 64, 65, 1000, 100003})
    {
        crossfade.toneA = toneLike(count + tailLength, 0.013f);
        crossfade.toneB = toneLike(count + tailLength, -0.37f);

        auto output = crossfade.runAll(count, count + tailLength);

        check(isSentinelFrom(output, count));
        check(count == 0 || output[count - 1] != sentinel);
    }
};

auto tShortBuffers = test("NativeKernel/buffersShorterThanTheExtentMatch") = []
{
    constexpr auto count = 300;
    auto crossfade = Crossfade {};

    for (auto length: {1, 3, 4, 5, 127, 128, 129, 299})
    {
        crossfade.toneA = toneLike(length, 0.013f);
        crossfade.toneB = toneLike(count, -0.37f);
        crossfade.runAll(count, count + tailLength);

        crossfade.toneA = toneLike(count, 0.013f);
        crossfade.toneB = toneLike(length, -0.37f);
        crossfade.runAll(count, count + tailLength);

        crossfade.toneB = toneLike(count, -0.37f);
        crossfade.runAll(count, length);
    }
};

auto tShortOutput = test("NativeKernel/storesPastTheOutputSlotAreDropped") = []
{
    constexpr auto count = 300;
    constexpr auto bound = 129;

    auto crossfade = Crossfade {};
    crossfade.toneA = toneLike(count, 0.013f);
    crossfade.toneB = toneLike(count, -0.37f);

    auto whole = crossfade.run(crossfade.interpreted, count, count);

    crossfade.forEachNative(
        [&](Executor& native)
        {
            auto output = makeFloats(count, sentinel);
            auto bindings = crossfade.bindingsTo(output);
            bindings.set(crossfade.kernel.output,
                         std::span {output.data(), (std::size_t) bound});
            check(native.dispatch(bindings, count));

            for (auto i = 0; i < bound; ++i)
                check(sameBits(output[i], whole[i]));

            check(isSentinelFrom(output, bound));
        });
};

auto tSpecialValues = test("NativeKernel/specialValuesMatchTheInterpreter") = []
{
    using Limits = std::numeric_limits<float>;

    auto specials = Vector<float> {0.f,
                                   -0.f,
                                   1.f,
                                   -1.f,
                                   Limits::quiet_NaN(),
                                   Limits::infinity(),
                                   -Limits::infinity(),
                                   Limits::denorm_min(),
                                   -Limits::denorm_min(),
                                   Limits::min() * 0.5f,
                                   Limits::min(),
                                   Limits::max(),
                                   Limits::lowest()};

    auto crossfade = Crossfade {};

    for (auto a: specials)
    {
        for (auto b: specials)
        {
            crossfade.toneA.add(a);
            crossfade.toneB.add(b);
        }
    }

    auto count = crossfade.toneA.size();

    for (auto blend: {0.f, 0.3f, 1.f, Limits::denorm_min(), Limits::infinity()})
    {
        crossfade.kernel.blend = blend;
        crossfade.runAll(count, count);
    }
};

auto tSplit = test("NativeKernel/aSplitDispatchGivesTheSameOutputAsOne") = []
{
    constexpr auto count = 10007;

    auto crossfade = Crossfade {};
    crossfade.toneA = toneLike(count, 0.013f);
    crossfade.toneB = toneLike(count, -0.37f);

    crossfade.checkSplitsMatch(crossfade.runAll(count, count + tailLength), count);
};

auto tRange = test("NativeKernel/aRangeWritesOnlyItsOwnGroups") = []
{
    constexpr auto count = 1000;
    constexpr auto groupWidth = 64;

    auto crossfade = Crossfade {};
    crossfade.toneA = toneLike(count, 0.013f);
    crossfade.toneB = toneLike(count, -0.37f);

    auto whole = crossfade.runAll(count, count);

    crossfade.forEachNative(
        [&](Executor& native)
        {
            auto output = makeFloats(count, sentinel);
            auto bindings = crossfade.bindingsTo(output);
            auto prepared = native.prepareDispatch(bindings, count);
            auto workspace = Workspace {native.plan()};

            check(native.dispatchGroups(prepared, 3, 2, workspace));

            for (auto i = 0; i < count; ++i)
            {
                auto isInRange = i >= 3 * groupWidth && i < 5 * groupWidth;
                check(sameBits(output[i], isInRange ? whole[i] : sentinel));
            }
        });
};

auto tIndirectRows = test("NativeKernel/indirectGroupRowsMatchTheInterpreter") = []
{
    constexpr auto count = 150;
    constexpr auto arguments = std::array<std::uint32_t, 3> {2, 3, 2};

    auto crossfade = Crossfade {};
    crossfade.toneA = toneLike(count, 0.013f);
    crossfade.toneB = toneLike(count, -0.37f);

    auto expected = makeFloats(count, sentinel);
    check(crossfade.interpreted.dispatchIndirect(
        crossfade.bindingsTo(expected), arguments, count));
    check(isSentinelFrom(expected, 128));

    crossfade.forEachNative(
        [&](Executor& native)
        {
            auto output = makeFloats(count, sentinel);
            check(native.dispatchIndirect(
                crossfade.bindingsTo(output), arguments, count));
            check(sameWords(bitsOf(output), bitsOf(expected)));
        });
};

auto tSmoothSizes = test("NativeKernel/smoothMatchesAtEverySize") = []
{
    auto smooth = Smooth {};

    // One either side of 4, 8 and 16 lanes, of four such registers, and of a
    // 64-thread group.
    for (auto count:
         {1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 1000, 100003})
    {
        smooth.kernel.length = (std::uint32_t) count;
        smooth.input = toneLike(count, 0.013f);

        auto output = smooth.runAll(count, count + tailLength);

        check(isSentinelFrom(output, count));
        check(output[count - 1] != sentinel);
    }
};

auto tSmoothLengths = test("NativeKernel/smoothMatchesAtAnyLength") = []
{
    constexpr auto count = 300;
    constexpr auto maxLength = std::numeric_limits<std::uint32_t>::max();

    auto smooth = Smooth {};
    smooth.input = toneLike(count, 0.013f);

    for (auto length: {0u,
                       1u,
                       2u,
                       3u,
                       5u,
                       16u,
                       100u,
                       299u,
                       300u,
                       301u,
                       1000u,
                       0x80000000u,
                       maxLength - 1u,
                       maxLength})
    {
        smooth.kernel.length = length;
        auto output = smooth.runAll(count, count + tailLength);
        check(isSentinelFrom(output, count));
    }
};

auto tSmoothShortInput = test("NativeKernel/smoothMatchesOnAShortInput") = []
{
    constexpr auto count = 300;
    auto smooth = Smooth {};

    for (auto inputLength: {1, 3, 4, 5, 127, 128, 129, 299})
    {
        smooth.input = toneLike(inputLength, 0.013f);

        for (auto length: {inputLength, count})
        {
            smooth.kernel.length = (std::uint32_t) length;
            smooth.runAll(count, count + tailLength);
        }
    }
};

auto tSmoothSplit = test("NativeKernel/smoothSplitsLikeOneDispatch") = []
{
    constexpr auto count = 10007;

    auto smooth = Smooth {};
    smooth.kernel.length = (std::uint32_t) count;
    smooth.input = toneLike(count, 0.013f);
    smooth.checkSplitsMatch(smooth.runAll(count, count + tailLength), count);
};
} // namespace NativeKernelTests
