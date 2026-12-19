#pragma once

#include "../Pipeline/VertexLayout.h"
#include "../Shader/ShaderSource.h"
#include "ShaderGraph.h"
#include "ShaderReflection.h"

#include <memory>

namespace eacp::GPU
{
struct GeneratedShader
{
    // Kernels only.
    DispatchRank dispatchRank() const;

    // Both false for a kernel.
    bool vertexReadsUniforms() const;
    bool fragmentReadsUniforms() const;

    bool vertexReadsTexture(int slot) const;

    // Pass Device::usesRayQueryFallback.
    const GeneratedShader& forRayQueries(bool fallback) const;

    ShaderSource source;
    VertexLayout vertexLayout;
    ShaderReflection reflection;

    // Null for a shader that traces no rays, and on WebGPU.
    std::shared_ptr<GeneratedShader> rayQueryFallback;
};
} // namespace eacp::GPU
