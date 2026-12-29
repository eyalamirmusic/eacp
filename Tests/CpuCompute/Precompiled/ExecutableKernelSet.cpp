#include "ExecutableKernels.h"
#include "LibraryKernel.h"

#include <eacp/GPU/Codegen/ShaderBuilder.h>
#include <eacp/GPU/Codegen/ShaderSets.h>

namespace
{
eacp::GPU::ShaderBuilder recordTriangleShader()
{
    using namespace eacp::GPU;

    auto builder = ShaderBuilder {};
    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float3>();
    auto varyingColor = builder.varying(color);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(varyingColor, 1.0f));

    return builder;
}
} // namespace

EACP_SHADER_SET()
{
    visit<PrecompiledKernels::ScaleKernel,
          PrecompiledKernels::SoftClipKernel,
          PrecompiledKernels::SineKernel,
          PrecompiledKernels::SharedKernel,
          PrecompiledKernels::ArcsineKernel>();
    visit(recordTriangleShader().graph());
}
