#pragma once

#include <eacp/Core/Utils/Containers.h>
#include <eacp/GPU/Codegen/ShaderGraph.h>

#include <cstdint>
#include <string>

namespace eacp::GPU::CpuCompute
{
struct RefusedKernel
{
    // The kernel's type, or its slot names when the graph carries no name.
    std::string name;
    std::string reason;
};

// The native sources of many kernels, spread over a fixed number of files.
// Kernels generating the same code count once, and the result is independent of
// the order they were added in.
class NativeKernelShards
{
public:
    // As in emitExportedNativeKernel.
    explicit NativeKernelShards(std::string setNameToUse);

    // Ignores a render shader.
    void add(const ShaderGraph& graph);

    int generatedCount() const { return kernels.size(); }

    // In name order, one for each name and reason.
    constexpr const Vector<RefusedKernel>& refused() const { return refusals; }

    // One file's text per shard. A named kernel's shard depends on its name
    // alone, so editing its body leaves every other shard as it was.
    Vector<std::string> sources(int shardCount) const;

    // The text of the one file registering the kernels of every shard.
    std::string registrationSource() const;

private:
    struct ShardedKernel
    {
        std::string name;
        std::string text;
        std::uint64_t identity = 0;
    };

    void addRefusal(const RefusedKernel& refusal);

    std::string setName;
    Vector<ShardedKernel> kernels;
    Vector<RefusedKernel> refusals;
};

// The build tool of eacp_add_precompiled_shaders' CPU_KERNELS: writes
// Kernels<N>.cpp, KernelRegistrations.cpp and InterpretedKernels.txt for every
// registered EACP_SHADER_SET(), leaving a file whose text is unchanged untouched.
// Returns the process exit code; a refused kernel is not a failure.
int runNativeKernelGenerator(int argc, const char* const* argv);
} // namespace eacp::GPU::CpuCompute
