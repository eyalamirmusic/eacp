#include "Common.h"
#include "GeneratedKernels.h"

#include <eacp/GPU/CpuCompute/NativeKernelEmitter.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

namespace NativeKernelEmitterTests
{
namespace
{
struct BodyKernel final : ComputeKernel
{
    using Body = std::function<void(BodyKernel&)>;

    explicit BodyKernel(Body bodyToRecord)
        : body(bodyToRecord)
    {
        compile();
    }

    void define() override { body(*this); }

    using ComputeKernel::atomicAdd;
    using ComputeKernel::atomicMax;
    using ComputeKernel::breakLoop;
    using ComputeKernel::caseOf;
    using ComputeKernel::groupId;
    using ComputeKernel::ifThen;
    using ComputeKernel::loop;
    using ComputeKernel::privateArray;
    using ComputeKernel::returnEarly;
    using ComputeKernel::shared;
    using ComputeKernel::storageBarrier;
    using ComputeKernel::switchOn;
    using ComputeKernel::threadId;
    using ComputeKernel::var;
    using ComputeKernel::write;

    Body body;
    Uniform<InputBuffer> input;
    Uniform<UIntInputBuffer> indices;
    Uniform<OutputBuffer> output;
    Uniform<AtomicBuffer> counters;
    Uniform<Float> gain;
    EACP_SHADER(input, indices, output, counters, gain)
};

NativeKernelSource emitBody(const BodyKernel::Body& body)
{
    return emitNativeKernel(BodyKernel {body}.graph(), {"Tests", "kernel"});
}

bool isRefusedFor(const BodyKernel::Body& body, std::string_view construct)
{
    auto source = emitBody(body);
    auto isNamed = Strings::contains(source.reason, construct);

    if (!isNamed)
        Console::print(Strings::format("    the reason is \"{}\"", source.reason));

    return !source.isValid() && source.text.empty() && isNamed;
}
} // namespace

auto tSwitch = test("NativeKernelEmitter/refusesASwitch") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto store = [&] { kernel.write(kernel.output, i, kernel.gain); };
            kernel.switchOn(i % 3u, kernel.caseOf(1, store));
        },
        "a switch"));
};

auto tLocals = test("NativeKernelEmitter/refusesLocalsOfOtherTypes") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto pair = kernel.var(toHalf(kernel.input.read2(i)));
            kernel.write(kernel.output, i, toFloat(pair.get().x()));
        },
        "a local variable of type half2"));

    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto values = kernel.privateArray(kernel.gain, kernel.gain);
            kernel.write(kernel.output, i, values[i]);
        },
        "a private array"));
};

auto tContinuingLocal =
    test("NativeKernelEmitter/refusesABodysLocalInTheContinuingBlock") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto step = kernel.var(0u);
            auto next = std::unique_ptr<Var<UInt>> {};
            kernel.loop(
                step.get() < i,
                [&] { next.reset(new Var<UInt> {kernel.var(step.get() + 1u)}); },
                [&] { step = next->get(); });
            kernel.write(kernel.output, i, kernel.gain);
        },
        "outside the block that declares it"));
};

auto tBarrier = test("NativeKernelEmitter/refusesABarrierOrThreadgroupMemory") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.write(kernel.output, i + 1u, kernel.gain);
            kernel.storageBarrier();
            kernel.write(kernel.output, i, kernel.output[i + 1u]);
        },
        "a barrier"));

    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto tile = kernel.shared<Float>(64);
            kernel.write(tile, i % 64u, kernel.input[i]);
            kernel.write(kernel.output, i, kernel.gain);
        },
        "threadgroup memory"));
};

auto tAtomic = test("NativeKernelEmitter/refusesAnAtomicMinimumOrMaximum") = []
{
    check(isRefusedFor([](BodyKernel& kernel)
                       { kernel.atomicMax(kernel.counters, kernel.threadId(), 1u); },
                       "an atomic minimum, maximum"));
};

auto tGroup = test("NativeKernelEmitter/refusesAValueOfTheGroupId") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto scaled = toFloat(kernel.groupId() * 3u);
            kernel.write(kernel.output, i, scaled);
        },
        "the group id"));
};

auto tStraightLine = test("NativeKernelEmitter/givesAStraightLineKernelNoMasks") = []
{
    auto source = emitNativeKernel(SmoothKernel {}.graph(), {"Tests", "kernel"});
    check(!Strings::contains(source.text, "leadingLanes"));
    check(!Strings::contains(source.text, "Active("));
};

auto tExpressions = test("NativeKernelEmitter/refusesWhatItHasNoOperationFor") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto pair = toHalf(kernel.input.read2(i));
            kernel.write(kernel.output, i, toFloat(any(pair < pair)));
        },
        "a value of type half2"));
};

auto tDivisions =
    test("NativeKernelEmitter/dividesByAUniformOrAConstantWithoutTheLanes") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto word = kernel.indices[i];
            auto number = toInt(word);
            auto pair = kernel.indices.read2(i);

            auto unsigneds = word / 3u + word % (i + 1u) + (pair / pair).x();
            auto signeds = number / 3 + number % -3 + number / toInt(i);
            kernel.write(kernel.output, i, toFloat(unsigneds) + toFloat(signeds));
        });

    check(source.isValid(), source.reason);

    for (auto text: {"UniformDivisor threeDivisor;",
                     "SignedUniformDivisor threeDivisor2;",
                     "SignedUniformDivisor minusThreeDivisor;",
                     "/ threeDivisor",
                     "/ threeDivisor2",
                     "% minusThreeDivisor",
                     "unsignedRemainder(",
                     "applyEach<UInt2Lanes>(unsignedQuotient, ",
                     "signedQuotient("})
        check(Strings::contains(source.text, text), source.text);
};

auto tBoolRelations = test("NativeKernelEmitter/comparesBools") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto isLow = kernel.input[i] < 1.0f;
            auto isEven = kernel.indices[i] == 0u;
            auto matches = toFloat(isLow == isEven) + toFloat(isLow != isEven);
            kernel.write(kernel.output, i, matches);
        });

    check(source.isValid(), source.reason);
    check(Strings::contains(source.text, "areEqual("), source.text);
    check(Strings::contains(source.text, "areDifferent("), source.text);
};

auto tIntegerVectors =
    test("NativeKernelEmitter/emitsIntegerAndBoolVectorsAComponentEach") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto pair = kernel.indices.read2(i);
            auto greatest = max(pair, pair * 3u);
            kernel.write(kernel.output, i, toFloat(any(greatest < pair)));
        });

    check(source.isValid(), source.reason);
    check(Strings::contains(source.text, "gatherTwoActive<U32>("), source.text);
    check(Strings::contains(source.text, "indicesValue * three"), source.text);
    check(Strings::contains(source.text, "applyEach<UInt2Lanes>(U32::max, "),
          source.text);
    check(Strings::contains(source.text, "anyOf("), source.text);
};

auto tVectorOperations =
    test("NativeKernelEmitter/widensAScalarBesideAFloatVector") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto quad = kernel.input.read4(i);
            kernel.write(kernel.output, i, max(quad * kernel.gain, kernel.gain));
        });

    check(source.isValid());
    check(Strings::contains(source.text, "inputValue * gain"));
    check(Strings::contains(source.text, "applyEach<Float4Lanes>(F32::fmax, "));
};

auto tMatrices = test("NativeKernelEmitter/readsAMatrixUniformWhole") = []
{
    auto source =
        emitNativeKernel(MatrixProductKernel<2, 3> {}.graph(), {"Tests", "kernel"});

    check(source.isValid(), source.reason);
    check(Strings::contains(source.text,
                            "transform(uniformLanes<Float2x3Lanes>(dispatch, "),
          source.text);
    check(Strings::contains(source.text, "matrixTimesVector(transform, "),
          source.text);
    check(Strings::contains(source.text, "transposeOf(transform)"), source.text);
};

auto tJoinedStores =
    test("NativeKernelEmitter/computesOnlyTheIndicesAStoreNames") = []
{
    constexpr auto indexSum = std::string_view {" + "};

    auto storesPairs = [](BodyKernel& kernel)
    {
        auto i = kernel.threadId();
        auto pair = kernel.input.read2(i);
        kernel.write(kernel.output, i, pair);
        kernel.write(kernel.output, i, pair * kernel.gain);
    };

    auto storesPairsInBranches = [](BodyKernel& kernel)
    {
        auto i = kernel.threadId();
        auto pair = kernel.input.read2(i);
        auto store = [&] { kernel.write(kernel.output, i, pair); };
        kernel.ifThen(kernel.input[i] < 1.0f, store);
        kernel.ifThen(kernel.input[i] > 2.0f, store);
    };

    auto storesPairsAndAnElement = [](BodyKernel& kernel)
    {
        auto i = kernel.threadId();
        auto pair = kernel.input.read2(i);
        kernel.write(kernel.output, i, pair);
        kernel.write(kernel.output, i, pair * kernel.gain);
        kernel.write(kernel.output, i * 2u + 1u, kernel.gain);
    };

    for (const auto& body:
         {BodyKernel::Body {storesPairs}, BodyKernel::Body {storesPairsInBranches}})
    {
        auto source = emitBody(body);
        check(source.isValid(), source.reason);
        check(!Strings::contains(source.text, indexSum), source.text);
    }

    auto source = emitBody(storesPairsAndAnElement);
    check(source.isValid(), source.reason);
    check(Strings::contains(source.text, indexSum), source.text);
};

namespace
{
int countOf(std::string_view text, std::string_view wanted)
{
    auto count = 0;

    for (auto at = text.find(wanted); at != std::string_view::npos;
         at = text.find(wanted, at + wanted.size()))
        ++count;

    return count;
}

bool runsInPasses(const NativeKernelSource& source)
{
    check(source.isValid(), source.reason);
    return Strings::contains(source.text, "forEachBlock(");
}

int countPasses(const NativeKernelSource& source)
{
    check(runsInPasses(source), source.text);
    return countOf(source.text, "for (auto lane = ");
}
} // namespace

auto tPasses = test("NativeKernelEmitter/splitsABodyAtItsMathCalls") = []
{
    auto saturator = emitNativeKernel(SaturatorKernel {}.graph(), {"Tests", "k"});
    check(countPasses(saturator) == 2, saturator.text);
    check(Strings::contains(saturator.text, "mapRow(esimd::tanh, "), saturator.text);
    check(!Strings::contains(saturator.text, "hyperbolicTangentOf"));

    auto besideEachOther = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto x = kernel.input[i];
            kernel.write(kernel.output, i, sin(x) + cos(x * 2.0f) * kernel.gain);
        });
    check(countPasses(besideEachOther) == 2, besideEachOther.text);

    auto chained = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto x = kernel.input[i];
            kernel.write(kernel.output, i, pow(exp(sin(x)), x) + cos(x));
        });
    check(countPasses(chained) == 4, chained.text);
    check(Strings::contains(chained.text, "zipRows(esimd::pow, "), chained.text);
};

auto tRepeatedLocalCalls =
    test("NativeKernelEmitter/sharesAPassBetweenCallsOfTheSameLocal") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto kept = kernel.var(kernel.input[i]);
            kernel.write(kernel.output, i, sin(kept.get()));
            kernel.write(kernel.output, i + 1u, sin(kept.get()) * 2.0f);
        });

    check(countPasses(source) == 2, source.text);
    check(countOf(source.text, "mapRow(") == 1, source.text);
};

auto tWhole = test("NativeKernelEmitter/keepsABodyAThreadCouldTellIsSplitWhole") = []
{
    auto emit = [](const ComputeKernel& kernel)
    { return emitNativeKernel(kernel.graph(), {"Tests", "kernel"}); };

    check(!runsInPasses(emit(CrossfadeKernel {})));
    check(!runsInPasses(emit(NestedCallsKernel {})));
    check(!runsInPasses(emit(InPlaceCallsKernel {})));
    check(!runsInPasses(emit(ComponentwiseCircularKernel<1, true> {})));
    check(!runsInPasses(emit(ComponentwiseHyperbolicKernel<1, true> {})));
    check(!runsInPasses(emit(ComponentwiseExponentialKernel<1, true> {})));
    check(!runsInPasses(emit(ComponentwisePowerKernel<1, true> {})));
    check(!runsInPasses(emit(NeighbourCallsKernel {})));

    check(!runsInPasses(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.write(kernel.output, i + 1u, sin(kernel.output[i]));
        })));

    check(!runsInPasses(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto x = kernel.output[i];
            kernel.write(kernel.output, i, sin(x));
            kernel.write(kernel.output, i * 2u, float2(x, x));
        })));

    check(!runsInPasses(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto x = kernel.output[i] + kernel.input[i];
            kernel.write(kernel.output, i, sin(x));
        })));

    check(!runsInPasses(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.atomicAdd(kernel.counters, i % 4u, 1u);
            kernel.write(kernel.output, i, sin(kernel.input[i]));
        })));

    check(!runsInPasses(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto x = kernel.input[i];
            kernel.ifThen(x < 0.0f, [&] { kernel.returnEarly(); });
            kernel.write(kernel.output, i, sin(x));
        })));
};

auto tOwnElements =
    test("NativeKernelEmitter/splitsABodyWhoseThreadsKeepToTheirOwnElements") = []
{
    auto saturator =
        emitNativeKernel(InPlaceSaturatorKernel {}.graph(), {"Tests", "kernel"});
    check(countPasses(saturator) == 2, saturator.text);

    auto calls =
        emitNativeKernel(OwnElementCallsKernel {}.graph(), {"Tests", "kernel"});
    check(runsInPasses(calls), calls.text);
    check(countOf(calls.text, "while (true)") == 1, calls.text);

    auto readsBack = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.write(kernel.output, i, sin(kernel.output[i]));
            kernel.write(kernel.output, i, tanh(kernel.output[i]));
        });
    const auto& text = readsBack.text;
    check(countPasses(readsBack) == 3, text);
    check(countOf(text, "loadLanes") == 2, text);
    check(text.find("storeLanes") < text.rfind("loadLanes"), text);
};

auto tSplitLoops =
    test("NativeKernelEmitter/splitsALoopEveryLaneLeavesTogether") = []
{
    auto emit = [](const ComputeKernel& kernel)
    {
        auto source = emitNativeKernel(kernel.graph(), {"Tests", "kernel"});
        check(runsInPasses(source), source.text);
        return source.text;
    };

    auto constant = emit(SubharmonicsKernel {});
    check(countOf(constant, "while (true)") == 1, constant);
    check(countOf(constant, "mapRow(esimd::fastSin, ") == 1, constant);

    auto uniform = emit(StagedSaturatorKernel {});
    check(countOf(uniform, "while (true)") == 1, uniform);
    check(countOf(uniform, "mapRow(") == 2, uniform);

    auto nested = emit(NestedLoopCallsKernel {});
    check(countOf(nested, "while (true)") == 2, nested);
    check(countOf(nested, "while (looping.any())") == 1, nested);

    auto continuing = emit(ContinuingLoopCallsKernel {});
    check(countOf(continuing, "while (true)") == 1, continuing);
    check(countOf(continuing, "break;") == 2, continuing);
};

auto tWholeLoops =
    test("NativeKernelEmitter/keepsALoopWholeThatLanesLeaveOnTheirOwn") = []
{
    using LoopBody = std::function<void(BodyKernel&, const Float&, Var<Float>&)>;

    // The call before the loop splits the body around it.
    auto keepsLoopWhole = [](auto makeStepCount, const LoopBody& loopBody)
    {
        auto source = emitBody(
            [&](BodyKernel& kernel)
            {
                auto i = kernel.threadId();
                auto x = kernel.input[i];
                auto total = kernel.var(sin(x));
                auto step = kernel.var(0u);
                auto stepCount = makeStepCount(kernel);

                kernel.loop(step.get() < stepCount,
                            [&]
                            {
                                loopBody(kernel, x, total);
                                step += 1u;
                            });
                kernel.write(kernel.output, i, total.get());
            });

        return runsInPasses(source)
               && !Strings::contains(source.text, "while (true)");
    };

    auto callsSine = [](BodyKernel&, const Float&, Var<Float>& total)
    { total = sin(total.get()); };

    auto fourSteps = [](BodyKernel&) { return 4u; };

    check(!keepsLoopWhole(fourSteps, callsSine));
    check(keepsLoopWhole([](BodyKernel& kernel) { return kernel.threadId() % 4u; },
                         callsSine));

    check(keepsLoopWhole(fourSteps,
                         [&](BodyKernel& kernel, const Float& x, Var<Float>& total)
                         {
                             callsSine(kernel, x, total);
                             kernel.ifThen(total.get() < x,
                                           [&] { kernel.breakLoop(); });
                         }));

    check(keepsLoopWhole(
        fourSteps,
        [&](BodyKernel& kernel, const Float& x, Var<Float>& total)
        { kernel.ifThen(total.get() < x, [&] { callsSine(kernel, x, total); }); }));

    check(keepsLoopWhole(fourSteps,
                         [](BodyKernel&, const Float& x, Var<Float>& total)
                         { total = total.get() * x; }));
};

auto tUnevenCounter =
    test("NativeKernelEmitter/keepsALoopWholeWhoseCounterABranchSets") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto x = kernel.input[i];
            auto total = kernel.var(sin(x));
            auto step = kernel.var(0u);

            kernel.ifThen(x < 0.0f, [&] { step = 2u; });
            kernel.loop(step.get() < 4u,
                        [&]
                        {
                            total = sin(total.get());
                            step += 1u;
                        });
            kernel.write(kernel.output, i, total.get());
        });

    check(runsInPasses(source), source.text);
    check(!Strings::contains(source.text, "while (true)"), source.text);
};

auto tManyLoopValues =
    test("NativeKernelEmitter/keepsALoopOfTooManyValuesForItsStackWhole") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            constexpr auto callCount = 65u;
            auto i = kernel.threadId();
            auto step = kernel.var(0u);

            kernel.loop(step.get() < 2u,
                        [&]
                        {
                            for (auto k = 0u; k < callCount; ++k)
                                kernel.write(kernel.output,
                                             i * callCount + k,
                                             sin(kernel.input[i + k]));
                            step += 1u;
                        });
            kernel.write(kernel.output, i, cos(kernel.input[i]));
        });

    check(countPasses(source) == 2, source.text);
    check(!Strings::contains(source.text, "while (true)"), source.text);
};

auto tManyValues =
    test("NativeKernelEmitter/keepsABodyOfTooManyValuesForItsStackWhole") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            constexpr auto callCount = 65u;
            auto i = kernel.threadId();

            for (auto k = 0u; k < callCount; ++k)
                kernel.write(
                    kernel.output, i * callCount + k, sin(kernel.input[i + k]));
        });

    check(!runsInPasses(source), source.text);
};

auto tLongFunction =
    test("NativeKernelEmitter/refusesAFunctionNamePastTheMargin") = []
{
    auto source = emitNativeKernel(CrossfadeKernel {}.graph(),
                                   {"Tests", std::string(60, 'k')});
    check(!source.isValid() && !source.reason.empty());
};

auto tText =
    test("NativeKernelEmitter/theTextIsTheSameEachTimeAndFitsTheMargin") = []
{
    constexpr auto margin = std::size_t {85};

    forEachGeneratedKernel(
        [&](const ComputeKernel& kernel, std::string_view name)
        {
            auto kernelName =
                NativeKernelName {"CpuComputeTests", std::string {name}};
            auto source = emitNativeKernel(kernel.graph(), kernelName);

            check(source.isValid());
            check(source.text == emitNativeKernel(kernel.graph(), kernelName).text);

            Strings::forEachLine(source.text,
                                 [&](std::string_view line)
                                 {
                                     check(line.size() <= margin);
                                     check(!line.ends_with(' '));
                                 });
        });
};
} // namespace NativeKernelEmitterTests
