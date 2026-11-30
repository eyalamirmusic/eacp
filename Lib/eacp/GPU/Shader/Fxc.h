#pragma once

#include <optional>
#include <string_view>

// The optimization level FXC compiles D3D12 shaders at run time
// (ShaderLibrary-Windows.cpp). Process-wide, like Dxc::setOptions, and portable
// so an app can set it on every platform; only D3D12's FXC path reads it.
// EACP_FXC_OPTIMIZATION, set to any optimizationName, overrides whatever the
// app chose. The build's precompiled DXBC has a level of its own,
// ShaderCompiler::Options::fxcOptimization, which neither of these touches.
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

inline constexpr auto environmentVariable =
    std::string_view {"EACP_FXC_OPTIMIZATION"};

// Takes effect for the next ShaderLibrary built.
void setOptimization(Optimization optimization);

// The environment's level when it names one, else the app's. A value that
// names none is logged once, with the accepted names, and ignored.
Optimization getOptimization();

// "default", "skip", "0", "1", "2" and "3".
std::string_view optimizationName(Optimization optimization);
std::optional<Optimization> parseOptimization(std::string_view name);

// "default, skip, 0, 1, 2 or 3", for an error that has to list them.
std::string_view acceptedNames();
} // namespace eacp::GPU::Fxc
