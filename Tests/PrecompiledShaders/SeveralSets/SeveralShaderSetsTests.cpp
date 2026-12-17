#include "ExecutableKernel.h"
#include "LibraryKernel.h"

#include <NanoTest/NanoTest.h>
#include <eacp/GPU/Shader/PrecompiledShaders.h>

// A static library and the executable linking it each call
// eacp_add_precompiled_shaders, so two embedded sets meet in one link. Both
// have to register: a declaration is embedded for every shader class a set
// visited, so each kernel's being declared says its set was found. Needs no
// device.

using namespace nano;
using namespace SeveralShaderSets;

auto tBothSetsLoad =
    test("PrecompiledShaderSets/theLibrarySetAndTheAppSetBothLoad") = []
{
    const auto executableKernel = ExecutableKernel {};

    check(Precompiled::isDeclared(getLibraryKernelSource()), "the library's set");
    check(Precompiled::isDeclared(executableKernel.source()), "the app's set");
};
