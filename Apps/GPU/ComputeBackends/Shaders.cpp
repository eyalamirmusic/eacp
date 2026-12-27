#include "Kernels.h"

#include <eacp/GPU/Codegen/ShaderSets.h>

EACP_SHADER_SET()
{
    using namespace ComputeBackendsDemo;

    visit<SoftClipKernel, SaturationKernel, SmoothingKernel, OscillatorBankKernel>();
}
