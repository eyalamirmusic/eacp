#include "LibraryKernel.h"

#include <eacp/GPU/Codegen/ShaderSets.h>

EACP_SHADER_SET()
{
    visit<PrecompiledKernels::LibraryKernel, PrecompiledKernels::SharedKernel>();
}
