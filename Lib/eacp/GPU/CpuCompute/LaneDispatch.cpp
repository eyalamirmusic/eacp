#include "LaneKernels.h"

#include <ESIMD/KernelTiers.h>

namespace eacp::GPU::CpuCompute
{
const LaneKernels& laneKernels() noexcept
{
    return esimd::widestKernel<LaneKernels>();
}
} // namespace eacp::GPU::CpuCompute
