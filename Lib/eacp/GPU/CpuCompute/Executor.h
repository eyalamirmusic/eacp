#pragma once

#include "Bindings.h"
#include "NativeKernel.h"
#include "Plan.h"
#include "Workspace.h"

#include <eacp/GPU/Codegen/ComputeKernel.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>

namespace eacp::GPU::CpuCompute
{
// A self-contained copy of a dispatch, uniforms included; groups are numbered
// x fastest, x + groupsX * (y + groupsY * z).
class PreparedDispatch
{
public:
    constexpr bool isValid() const { return valid; }

    // Zero for an extent of zero, which is valid and runs nothing.
    constexpr std::int64_t groupCount() const { return totalGroups; }
    constexpr const std::array<std::uint32_t, 3>& groups() const
    {
        return groupsPerAxis;
    }

private:
    friend class Executor;

    std::array<NativeSlot, Plan::maxSlots> slots {};
    std::array<Word, Plan::maxUniformWords> uniforms {};
    std::array<std::uint32_t, 3> extents {};
    std::array<std::uint32_t, 3> groupsPerAxis {};
    std::int64_t totalGroups = 0;
    std::uint64_t planSerial = 0;
    bool valid = false;
};

// Runs a compute kernel on the calling thread: the native kernel registered for
// its graph, or else the interpreter. The constructor allocates and locks; a
// dispatch allocates, locks and logs nothing, so it can run on an audio thread.
class Executor
{
public:
    // Reads the kernel's uniforms at every dispatch; the kernel must outlive
    // the executor.
    explicit Executor(ComputeKernel& kernel, Plan::Options options = {});

    // Uniforms are set by slot with setUniform; the graph is not kept.
    explicit Executor(const ShaderGraph& graph, Plan::Options options = {});

    Executor(const Executor&) = delete;
    Executor& operator=(const Executor&) = delete;

    constexpr bool isValid() const { return executionPlan.isValid(); }
    constexpr const std::string& reason() const { return executionPlan.reason(); }
    constexpr const Plan& plan() const { return executionPlan; }

    // Packed as Uniform<T>::value is; bytes must be the slot type's byteSize.
    // Over a kernel, the member walk overwrites it at the next dispatch.
    bool setUniform(int slot, const void* data, int bytes);

    // Runs in place of the interpreter and must compute what the graph does;
    // null interprets, a registered kernel or not. Not while a dispatch is
    // running.
    void setNativeKernel(NativeKernel function);
    constexpr bool usesNativeKernel() const { return nativeKernel != nullptr; }

    // Extents in threads. False, and nothing run, only for an invalid plan, a
    // kernel of another rank or a bad slot; an extent of zero runs nothing.
    bool dispatch(const Bindings& bindings, int count);
    bool dispatch(const Bindings& bindings, int width, int height);
    bool dispatch(const Bindings& bindings, int width, int height, int depth);

    // Group counts, not threads, from the DispatchArguments at
    // arguments[offsetInElements]; guardCount is the bounds guard's extent.
    bool dispatchIndirect(const Bindings& bindings,
                          std::span<const std::uint32_t> arguments,
                          int guardCount,
                          int offsetInElements = 0);

    // Copies the bindings and uniforms; later changes to the executor leave
    // the result as it was.
    PreparedDispatch prepareDispatch(const Bindings& bindings, int count);
    PreparedDispatch
        prepareDispatch(const Bindings& bindings, int width, int height);
    PreparedDispatch
        prepareDispatch(const Bindings& bindings, int width, int height, int depth);
    PreparedDispatch
        prepareDispatchIndirect(const Bindings& bindings,
                                std::span<const std::uint32_t> arguments,
                                int guardCount,
                                int offsetInElements = 0);

    // Runs groups [first, first + count), clamped to [0, groupCount()). Safe
    // from many threads at once, each with its own workspace made from plan().
    bool dispatchGroups(const PreparedDispatch& prepared,
                        std::int64_t first,
                        std::int64_t count,
                        Workspace& workspace) const;

private:
    using GridSize = std::array<int, 3>;

    PreparedDispatch
        prepare(const Bindings& bindings, DispatchRank rank, GridSize extents);
    bool resolveSlots(const Bindings& bindings, PreparedDispatch& prepared) const;
    void readUniforms(PreparedDispatch& prepared);
    bool runWhole(const PreparedDispatch& prepared);

    Plan executionPlan;
    Workspace scratch;
    Vector<Word> uniformBlock;
    ComputeKernel* kernel = nullptr;
    NativeKernel nativeKernel = nullptr;
};
} // namespace eacp::GPU::CpuCompute
