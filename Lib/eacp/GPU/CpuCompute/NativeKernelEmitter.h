#pragma once

#include <eacp/Core/Utils/Containers.h>
#include <eacp/GPU/Codegen/ShaderGraph.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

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

struct ExportedNativeKernel
{
    NativeKernelSource source;

    // As identifyNativeKernel gives it; meaningless when the source is not valid.
    std::uint64_t identity = 0;
};

// The same code named after its identity, exporting a GeneratedKernel to the
// registration file. For esimd_target_kernel_sources. `setName` is a C++
// identifier no other target linked into the same binary uses.
ExportedNativeKernel emitExportedNativeKernel(const ShaderGraph& graph,
                                              std::string_view setName);

// A source file with a NativeKernelRegistration of each kernel exported under
// `setName`, to compile once, at the settings of the target holding them.
std::string emitNativeKernelRegistrations(const Vector<std::uint64_t>& identities,
                                          std::string_view setName);
} // namespace eacp::GPU::CpuCompute
