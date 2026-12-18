#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace eacp::GPU::Spirv
{
enum class Stage
{
    Vertex,
    Fragment,
    Compute
};

enum class Target
{
    vulkan11Spirv13,
    vulkan11Spirv14,
    vulkan13Spirv16
};

// A ray query (GL_EXT_ray_query, SPV_KHR_ray_query) needs SPIR-V 1.4, so a
// source that traces is compiled for the lowest target at or above it. A
// device with ray queries is on a 1.4 target already (VulkanShared), so this
// changes only what the precompiler writes under vulkan11Spirv13's name, which
// no device that traces ever reads.
constexpr Target targetForRayQueries(Target target)
{
    return target == Target::vulkan11Spirv13 ? Target::vulkan11Spirv14 : target;
}

// Whether GLSL text declares a ray query: what a hand-written source that did
// not set ShaderSource::usesRayQueries, and the precompiler, which sees only
// text, go by.
inline bool declaresRayQueries(std::string_view glsl)
{
    return glsl.find("GL_EXT_ray_query") != std::string_view::npos;
}

// The target as a precompiled shader's resource name spells it. Defined in
// eacp-gpu-codegen (Shader/PrecompiledNames.cpp) rather than here, so a build
// where eacp-spirv is not built can still name one.
std::string_view targetName(Target target);

// The log is empty on a clean compile, and holds glslang's warnings beside a
// successful one as well as its errors beside a failure. Its diagnostics carry
// a column as well
// as a line - `ERROR: 0:12:5: 'name' : text` - for parseGlslangLog
// (Shader/CompilationInfo.h).
struct CompileResult
{
    bool succeeded() const;

    Vector<uint32_t> words;
    std::string log;
};

// One stage of a whole GLSL 450 source, for `target`. Defines
// EACP_VERTEX or EACP_FRAGMENT ahead of it; the entry point is always main.
CompileResult compileGlsl(Stage stage,
                          const std::string& source,
                          Target target = Target::vulkan13Spirv16);

// Builds glslang's symbol tables, a one-time 90 ms the first compileGlsl would
// otherwise pay. Idempotent and thread-safe.
void warmUp();
} // namespace eacp::GPU::Spirv
