#pragma once

#include "Plan.h"

#include <cstdint>
#include <functional>

namespace eacp::GPU::CpuCompute
{
enum class KernelPassItemKind : std::uint8_t
{
    Node,
    Step,

    // The braces of a loop whose iterations each run passes of their own, and the
    // tests that end it, on its step's value being false or true.
    OpenLoop,
    ExitLoopUnless,
    ExitLoopIf,
    CloseLoop
};

// A value to compute, or a step of the kernel to run, in one of the passes over a
// block of threads.
struct KernelPassItem
{
    KernelPassItemKind kind = KernelPassItemKind::Node;
    int pass = 0;
    int node = -1;

    // The step's position, and the end of its Plan block.
    int position = -1;
    int blockEnd = -1;

    // Run once for the block, before the pass over its threads: the same in every
    // lane.
    bool isShared = false;
};

struct KernelPassOptions
{
    std::function<bool(int node)> isBlockCall;

    // Whether a loop that every lane leaves together runs passes in each iteration.
    bool splitsLoops = true;
};

// Orders the kernel's body into passes, so that each call `isBlockCall` accepts
// runs over the whole block between the pass that computes its operands and the
// one after. Empty when no call splits it, or when a thread could tell.
Vector<KernelPassItem> scheduleKernelPasses(const ShaderGraph& graph,
                                            const Plan& plan,
                                            const KernelPassOptions& options);
} // namespace eacp::GPU::CpuCompute
