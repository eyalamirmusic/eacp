#pragma once

#include <eacp/GPU/Codegen/ShaderGraph.h>

#include <cstdint>
#include <optional>
#include <string>

namespace eacp::GPU::CpuCompute
{
class Plan;

// The NativeKernel to define, its namespace spelled as `a::b`.
struct NativeKernelName
{
    std::string enclosingNamespace;
    std::string function;
};

struct NativeKernelSource
{
    constexpr bool isValid() const { return reason.empty(); }

    std::string text;

    // Names the first construct the generator has no C++ for.
    std::string reason;
};

// A C++ source file, to compile against ESIMD, computing what the interpreter
// does bit for bit, but for the bits of a NaN made from a negated operand. A
// thread sees its own stores in statement order; threads that store to, or read,
// one another's elements without an atomic do so in no particular order.
NativeKernelSource emitNativeKernel(const ShaderGraph& graph,
                                    const NativeKernelName& name);

// The hash of the text emitNativeKernel gives under one fixed name, so equal for
// equal code; none for a kernel it refuses. `plan` must be made from `graph`.
std::optional<std::uint64_t> identifyNativeKernel(const ShaderGraph& graph,
                                                  const Plan& plan);

// The same code named after its identity, and a NativeKernelRegistration of it.
// Every name in the file is local to it, or to its target when the build compiles
// it for more than one instruction set (NativeKernelTiers.h).
NativeKernelSource emitRegisteredNativeKernel(const ShaderGraph& graph);
} // namespace eacp::GPU::CpuCompute
