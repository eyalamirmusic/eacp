#include "ExecutableKernel.h"

#include <eacp/GPU/Codegen/ShaderSets.h>

EACP_SHADER_SET()
{
    visit<SeveralShaderSets::ExecutableKernel>();
}
