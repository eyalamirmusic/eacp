#include "BaselineExecutor.h"
#include "BenchKernels.h"
#include "Common.h"
#include "CountingHeap.h"
#include "InterpretedExecutor.h"
#include "StreamKernels.h"

#include <ESIMD/KernelTiers.h>
#include <eacp/GPU/CpuCompute/LaneKernels.h>
#include <eacp/GPU/CpuCompute/NativeKernelEmitter.h>
#include <eacp/GPU/CpuCompute/NativeKernelRegistry.h>

#include <NanoTest/NanoTest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

namespace NativeKernelRegistryTests
{

// An executor finding the native kernel registered for its graph, or interpreting.

namespace
{
constexpr auto elementCount = 100;
constexpr auto registeredAnswer = 42.f;
constexpr auto otherAnswer = 43.f;

struct ScaleKernel final : ComputeKernel
{
    explicit ScaleKernel(float factorToUse = 2.f, int groupWidth = 64)
        : ComputeKernel({groupWidth})
        , factor(factorToUse)
    {
        compile();
    }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * factor * gain + bias);
    }

    float factor;
    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> gain;
    Uniform<Float> bias;
    EACP_SHADER(input, output, gain, bias)
};

struct SwappedSlotsKernel final : ComputeKernel
{
    SwappedSlotsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * 2.f * gain + bias);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> gain;
    Uniform<Float> bias;
    EACP_SHADER(output, input, gain, bias)
};

struct SwappedUniformsKernel final : ComputeKernel
{
    SwappedUniformsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * 2.f * gain + bias);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> gain;
    Uniform<Float> bias;
    EACP_SHADER(input, output, bias, gain)
};

struct UnsupportedKernel final : ComputeKernel
{
    UnsupportedKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, asin(input[i]));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

template <int answer>
void storeAnswer(const NativeDispatch& dispatch, NativeGroupRange)
{
    const auto& output = dispatch.slots[1];
    auto* elements = static_cast<float*>(static_cast<void*>(output.data));

    for (auto i = Word {0}; i < output.count; ++i)
        elements[i] = (float) answer;
}

std::optional<std::uint64_t> identityOf(const ComputeKernel& kernel)
{
    return identifyNativeKernel(kernel.graph(), Plan {kernel.graph()});
}

template <int answer = 42>
NativeKernelRegistration registerAnswerFor(const ComputeKernel& kernel)
{
    return {identityOf(kernel).value(), storeAnswer<answer>};
}

template <typename Kernel>
bool findsNative(Kernel kernel)
{
    return Executor {kernel}.usesNativeKernel();
}

float firstOutputOf(Executor& executor, ScaleKernel& kernel)
{
    kernel.gain = 1.f;
    kernel.bias = 0.5f;

    auto input = makeFloats(elementCount, 3.f);
    auto output = makeFloats(elementCount, 0.f);
    auto bindings = Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.output, output);
    check(executor.dispatch(bindings, elementCount));
    return output[0];
}
} // namespace

auto tIdentity = test("NativeKernelRegistry/identityFollowsWhatTheCodeDoes") = []
{
    auto identity = identityOf(ScaleKernel {});

    check(identity.has_value());
    check(identity == identityOf(ScaleKernel {}));
    check(identity != identityOf(ScaleKernel {3.f}));
    check(identity != identityOf(ScaleKernel {2.f, 32}));
    check(identity != identityOf(SwappedSlotsKernel {}));
    check(identity != identityOf(SwappedUniformsKernel {}));
    check(!identityOf(UnsupportedKernel {}).has_value());
};

auto tMatch = test("NativeKernelRegistry/onlyAnIdenticalKernelMatches") = []
{
    check(!findsNative(ScaleKernel {}));

    auto registration = registerAnswerFor(ScaleKernel {});

    auto kernel = ScaleKernel {};
    auto executor = Executor {kernel};
    check(executor.usesNativeKernel());
    check(firstOutputOf(executor, kernel) == registeredAnswer);

    check(!findsNative(ScaleKernel {3.f}));
    check(!findsNative(ScaleKernel {2.f, 32}));
    check(!findsNative(SwappedSlotsKernel {}));
    check(!findsNative(SwappedUniformsKernel {}));
};

auto tOptions = test("NativeKernelRegistry/batchOptionsAndABareGraphMatch") = []
{
    auto registration = registerAnswerFor(ScaleKernel {});
    auto kernel = ScaleKernel {};

    check(Executor {kernel, PlanOptions {1}}.usesNativeKernel());
    check(Executor {kernel.graph()}.usesNativeKernel());
};

auto tUnsupported = test("NativeKernelRegistry/anUnsupportedKernelInterprets") = []
{
    auto registration = registerAnswerFor(ScaleKernel {});
    auto kernel = UnsupportedKernel {};
    auto executor = Executor {kernel};

    check(executor.isValid());
    check(!executor.usesNativeKernel());
    check(!emitExportedNativeKernel(kernel.graph(), "Tested").source.isValid());
};

auto tNull = test("NativeKernelRegistry/aNullNativeKernelInterprets") = []
{
    auto registration = registerAnswerFor(ScaleKernel {});
    auto kernel = ScaleKernel {};
    auto executor = Executor {kernel};

    executor.setNativeKernel(nullptr);
    check(!executor.usesNativeKernel());
    check(firstOutputOf(executor, kernel) == 6.5f);
};

auto tRemoval = test("NativeKernelRegistry/aRegistrationEndsWithItsObject") = []
{
    auto kernel = ScaleKernel {};
    auto identity = identityOf(kernel).value();
    auto first =
        std::make_unique<NativeKernelRegistration>(identity, storeAnswer<42>);
    auto second =
        std::make_unique<NativeKernelRegistration>(identity, storeAnswer<43>);

    first.reset();
    auto executor = Executor {kernel};
    check(firstOutputOf(executor, kernel) == otherAnswer);

    second.reset();
    check(findRegisteredNativeKernel(identity).widest == nullptr);
    check(!findsNative(ScaleKernel {}));
    check(executor.usesNativeKernel());
};

auto tThreads = test("NativeKernelRegistry/registeringWhileExecutorsAreMade") = []
{
    if (!Platform::hasThreads())
        return;

    auto kernel = ScaleKernel {};
    auto kept = registerAnswerFor(kernel);
    auto registering = Threads::Thread {
        []
        {
            for (auto identity = std::uint64_t {0}; identity < 2000; ++identity)
                auto passing = NativeKernelRegistration {identity, storeAnswer<43>};
        }};

    for (auto made = 0; made < 100; ++made)
        check(Executor {kernel}.usesNativeKernel());

    registering.join();
};

auto tText = test("NativeKernelRegistry/theExportedTextIsNamedByItsIdentity") = []
{
    auto kernel = ScaleKernel {};
    auto [source, identity] = emitExportedNativeKernel(kernel.graph(), "Tested");
    auto hash = Strings::formatHex(identityOf(kernel).value());

    check(source.isValid());
    check(identity == identityOf(kernel));
    check(Strings::contains(source.text, "void kernel" + hash + "("));
    check(Strings::contains(source.text, "0x" + hash + "ull>;"));
    check(Strings::contains(source.text, "Generated::kernel" + hash + "};"));
};

#if EACP_GENERATED_KERNELS
auto tGenerated = test("NativeKernelRegistry/aGeneratedKernelIsFound") = []
{
    check(hasRegisteredNativeKernels());
    check(findsNative(CrossfadeKernel {}));
    check(findsNative(SmoothKernel {}));
};

auto tTiers = test("NativeKernelRegistry/aGeneratedKernelHasTheTiersTheCpuRuns") = []
{
    auto tiers = findTiers(CrossfadeKernel {});
    auto laneTiers = esimd::runnableKernels<LaneKernels>().size();

    check(tiers.baseline != nullptr);
    check(tiers.widest != nullptr);
    check((tiers.baseline != tiers.widest) == (laneTiers > 1));
};

auto tNoAllocation =
    test("NativeKernelRegistry/aDispatchOfAFoundKernelAllocatesNothing") = []
{
    using ExecutorTests::allocationsCounted;
    using ExecutorTests::countingHeap;
    using ExecutorTests::releasesCounted;

    auto kernel = CrossfadeKernel {};
    auto executor = Executor {kernel};
    check(executor.usesNativeKernel());

    auto toneA = makeFloats(elementCount, 1.f);
    auto toneB = makeFloats(elementCount, 2.f);
    auto output = makeFloats(elementCount, 0.f);
    auto bindings = Bindings {};
    bindings.set(kernel.toneA, toneA);
    bindings.set(kernel.toneB, toneB);
    bindings.set(kernel.output, output);

    allocationsCounted = 0;
    releasesCounted = 0;
    countingHeap = true;
    auto ran = executor.dispatch(bindings, elementCount);
    countingHeap = false;

    check(ran);
    check(allocationsCounted.load() == 0);
    check(releasesCounted.load() == 0);
};

auto tNoBlockAllocation =
    test("NativeKernelRegistry/aDispatchCallingArrayFunctionsAllocatesNothing") = []
{
    using ExecutorTests::allocationsCounted;
    using ExecutorTests::countingHeap;

    auto kernel = DampedSineKernel {};
    auto executor = Executor {kernel};
    check(executor.usesNativeKernel());

    auto as = makeFloats(elementCount, 1.f);
    auto bs = makeFloats(elementCount, 2.f);
    auto output = makeFloats(elementCount, 0.f);
    auto bindings = Bindings {};
    bindings.set(kernel.as, as);
    bindings.set(kernel.bs, bs);
    bindings.set(kernel.output, output);

    allocationsCounted = 0;
    countingHeap = true;
    auto ran = executor.dispatch(bindings, elementCount);
    countingHeap = false;

    check(ran);
    check(allocationsCounted.load() == 0);
};
#endif
} // namespace NativeKernelRegistryTests
