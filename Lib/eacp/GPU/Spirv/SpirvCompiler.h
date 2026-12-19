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

// The lowest target at or above SPIR-V 1.4, which ray queries need.
constexpr Target targetForRayQueries(Target target)
{
    return target == Target::vulkan11Spirv13 ? Target::vulkan11Spirv14 : target;
}

inline bool declaresRayQueries(std::string_view glsl)
{
    return glsl.find("GL_EXT_ray_query") != std::string_view::npos;
}

// As a precompiled shader's resource name spells it. Defined in
// eacp-gpu-codegen.
std::string_view targetName(Target target);

// `log` holds glslang's warnings and errors, empty on a clean compile, as
// `ERROR: 0:12:5: 'name' : text` lines for parseGlslangLog.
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

// Builds glslang's symbol tables ahead of the first compileGlsl. Idempotent and
// thread-safe.
void warmUp();
} // namespace eacp::GPU::Spirv
