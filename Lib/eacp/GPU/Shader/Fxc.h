#pragma once

#include <optional>
#include <string_view>

// Process-wide; only D3D12's run-time FXC compiles read it. See "FXC's
// optimization level" in GPU/README.md.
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

// The environment's level when it names one, else the app's.
Optimization getOptimization();

// "default", "skip", "0", "1", "2" and "3".
std::string_view optimizationName(Optimization optimization);
std::optional<Optimization> parseOptimization(std::string_view name);

// "default, skip, 0, 1, 2 or 3".
std::string_view acceptedNames();
} // namespace eacp::GPU::Fxc
