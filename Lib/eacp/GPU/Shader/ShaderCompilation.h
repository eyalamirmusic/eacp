#pragma once

#include "CompilationInfo.h"

#include <functional>
#include <string>
#include <string_view>

namespace eacp::GPU
{
struct ShaderSource;

// One shader library made from its source, or loaded precompiled, as the
// handler sees it.
struct ShaderCompilation
{
    // The shader class's name (ShaderSource::name), or "shader <key>" for a
    // source that has none, <key> being Precompiled::keyFor of its text.
    std::string shaderName;

    // Errors and warnings each carry their stage where the backend compiles
    // stages apart.
    CompilationInfo info;

    // "Metal", "FXC", "DXC" or "glslang"; empty where no compiler ran.
    std::string_view compiler;

    bool isPrecompiled = false;
};

using ShaderCompilationHandler = std::function<void(const ShaderCompilation&)>;

// Called once for every shader library made, a clean compile included, on the
// thread that made it: the caller of prepare(), or a ShaderWarmUp's worker
// thread for the shaders it warms. The build-time shader tool calls it once per
// blob it compiles. With none set, or after an empty one, the default writes each
// warning and error to stderr and carries on.
void setShaderCompilationHandler(ShaderCompilationHandler handler);

// The default's lines: "<shaderName> (<compiler>): error 7:16 (fragment): text".
std::string
    describeShaderCompilationDiagnostics(const ShaderCompilation& compilation);

namespace Detail
{
ShaderCompilation makeShaderCompilation(const ShaderSource& source,
                                        std::string_view compiler,
                                        const CompilationInfo& info,
                                        bool isPrecompiled = false);

void handleShaderCompilation(const ShaderCompilation& compilation);
} // namespace Detail
} // namespace eacp::GPU
