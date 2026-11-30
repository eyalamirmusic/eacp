#include <eacp/Core/Utils/WinInclude.h>

#include "CodegenCommon.h"

#include <eacp/GPU/Shader/FxcFlags-Windows.h>

namespace FxcFlagsTests
{
using namespace nano;
using namespace eacp::GPU;
using Fxc::Optimization;

auto tEachLevelIsItsFlag = test("FxcFlags/eachLevelAddsItsFlagToStrictness") = []
{
    constexpr auto strict = UINT {D3DCOMPILE_ENABLE_STRICTNESS};

    check(Fxc::compileFlags(Optimization::standard) == strict);
    check(Fxc::compileFlags(Optimization::skip)
          == (strict | D3DCOMPILE_SKIP_OPTIMIZATION));
    check(Fxc::compileFlags(Optimization::level0)
          == (strict | D3DCOMPILE_OPTIMIZATION_LEVEL0));
    check(Fxc::compileFlags(Optimization::level1)
          == (strict | D3DCOMPILE_OPTIMIZATION_LEVEL1));
    check(Fxc::compileFlags(Optimization::level2)
          == (strict | D3DCOMPILE_OPTIMIZATION_LEVEL2));
    check(Fxc::compileFlags(Optimization::level3)
          == (strict | D3DCOMPILE_OPTIMIZATION_LEVEL3));
};

// FXC's own default is level 1, whose flag is zero, so "default" and "1" ask
// for the same compile.
auto tTheDefaultIsLevelOne = test("FxcFlags/theDefaultIsFxcsLevelOne") = []
{
    check(Fxc::compileFlags(Optimization::standard)
          == Fxc::compileFlags(Optimization::level1));
};
} // namespace FxcFlagsTests
