#pragma once

#include "../Codegen/ShaderGraph.h"

namespace eacp::GPU
{
struct DispatchGroups
{
    ThreadGroupShape count;
    ThreadGroupShape threadsPerGroup;
};

// `declared`, or the rank's default where the pipeline declares none.
ThreadGroupShape threadGroupShapeFor(DispatchRank rank, ThreadGroupShape declared);

// The whole groups that cover the extents, which are in threads and positive.
DispatchGroups dispatchGroupsCovering(ThreadGroupShape threadsPerGroup,
                                      int width,
                                      int height = 1,
                                      int depth = 1);
} // namespace eacp::GPU
