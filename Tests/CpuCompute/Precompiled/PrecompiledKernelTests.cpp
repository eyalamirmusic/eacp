#include "ExecutableKernels.h"
#include "LibraryKernel.h"

#include "../Common.h"
#include "../Native/BaselineExecutor.h"
#include "../Native/InterpretedExecutor.h"

#include <NanoTest/NanoTest.h>

#include <span>

// Kernels a build generated through CPU_KERNELS, in an executable's set and in
// that of a static library it links.

using namespace nano;

namespace PrecompiledKernelTests
{
using namespace PrecompiledKernels;
using namespace CpuComputeTests;

namespace
{
constexpr auto valueCount = 1003;

template <typename Kernel>
Words run(Executor& executor, Kernel& kernel)
{
    auto input = Vector<float> {};

    for (auto i = 0; i < valueCount; ++i)
        input.add(static_cast<float>(i - valueCount / 2) * 0.01f);

    auto output = makeFloats(valueCount, -99.0f);
    auto bindings = Bindings {};
    bindings.set(kernel.input, std::span<const float> {input});
    bindings.set(kernel.output, std::span<float> {output});
    kernel.amount = 1.75f;

    check(executor.dispatch(bindings, valueCount), executor.reason());
    return bitsOf(output);
}

template <typename Kernel>
void checkAgainstInterpreter(Kernel kernel, bool isGenerated)
{
    auto executor = Executor {kernel};
    auto baseline = BaselineExecutor {kernel};
    auto interpreter = InterpretedExecutor {kernel};

    check(executor.usesNativeKernel() == isGenerated);
    check(baseline.usesNativeKernel() == isGenerated);
    check(!interpreter.usesNativeKernel());

    auto expected = run(interpreter, kernel);
    check(run(executor, kernel) == expected);
    check(run(baseline, kernel) == expected);
}
} // namespace

auto tExecutableKernels =
    test("PrecompiledKernels/anExecutableRunsItsGeneratedKernels") = []
{
    checkAgainstInterpreter(ScaleKernel {}, true);
    checkAgainstInterpreter(SoftClipKernel {}, true);
    checkAgainstInterpreter(SineKernel {}, true);
};

auto tRefusedKernel = test("PrecompiledKernels/aRefusedKernelInterprets") = []
{ checkAgainstInterpreter(ArcsineKernel {}, false); };

auto tLibraryKernel =
    test("PrecompiledKernels/anExecutableRunsTheKernelsOfALibraryItLinks") = []
{ checkAgainstInterpreter(makeLibraryKernel(), true); };

auto tSharedKernel =
    test("PrecompiledKernels/aKernelInTheSetsOfBothLinksAndRuns") = []
{ checkAgainstInterpreter(SharedKernel {}, true); };
} // namespace PrecompiledKernelTests
