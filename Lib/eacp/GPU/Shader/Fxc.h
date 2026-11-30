#pragma once

#include <optional>
#include <string_view>

// The optimization level FXC compiles D3D12 shaders at, both at run time
// (ShaderLibrary-Windows.cpp) and at build time (eacp-shader-compiler's DXBC).
// Process-wide, like Dxc::setOptions, and portable so an app can set it on
// every platform; only D3D12's FXC path reads it. EACP_FXC_OPTIMIZATION, set to
// any optimizationName, overrides whatever the app chose.
namespace eacp::GPU::Fxc
{
enum class Optimization
{
    standard,
    skip,
    level0,
    level1,
    level2,
    level3
};

// Takes effect for the next ShaderLibrary built.
void setOptimization(Optimization optimization);
Optimization getOptimization();

// "default", "skip", "0", "1", "2" and "3".
std::string_view optimizationName(Optimization optimization);
std::optional<Optimization> parseOptimization(std::string_view name);
} // namespace eacp::GPU::Fxc
