#include "DispatchGroups.h"

#include "ComputePass.h"

namespace eacp::GPU
{
namespace
{
int groupsCovering(int threads, int groupSize)
{
    return (int) (((std::int64_t) threads + groupSize - 1) / groupSize);
}
} // namespace

ThreadGroupShape threadGroupShapeFor(DispatchRank rank, ThreadGroupShape declared)
{
    if (declared.isSet())
        return declared;

    switch (rank)
    {
        case DispatchRank::OneD:
            return {ComputePass::threadGroupWidth, 1, 1};
        case DispatchRank::TwoD:
            return {
                ComputePass::threadGroupSize2D, ComputePass::threadGroupSize2D, 1};
        case DispatchRank::ThreeD:
            return {ComputePass::threadGroupSize3D,
                    ComputePass::threadGroupSize3D,
                    ComputePass::threadGroupSize3D};
    }

    return declared;
}

DispatchGroups dispatchGroupsCovering(ThreadGroupShape threadsPerGroup,
                                      int width,
                                      int height,
                                      int depth)
{
    return {{groupsCovering(width, threadsPerGroup.x),
             groupsCovering(height, threadsPerGroup.y),
             groupsCovering(depth, threadsPerGroup.z)},
            threadsPerGroup};
}
} // namespace eacp::GPU
