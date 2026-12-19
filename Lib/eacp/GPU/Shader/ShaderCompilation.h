#pragma once

#include "CompilationInfo.h"

#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace eacp::GPU
{
struct ShaderSource;

struct ShaderCompilation
{
    // ShaderSource::name, or "shader <Precompiled::keyFor>" for an unnamed one.
    std::string shaderName;

    CompilationInfo info;

    // "Metal", "FXC", "DXC", "glslang" or "Tint"; empty where no compiler ran.
    std::string compiler;

    bool isPrecompiled = false;
};

using ShaderCompilationHandler = std::function<void(const ShaderCompilation&)>;

// The default handler: each warning and error to stderr.
void printShaderCompilationDiagnostics(const ShaderCompilation& compilation);

// Called for every library made, on the thread that made it (a ShaderWarmUp's
// worker for those it warms). An empty handler restores the default.
void setShaderCompilationHandler(ShaderCompilationHandler handler);

// "<shaderName> (<compiler>): error 7:16 (fragment): text", one per line.
std::string
    describeShaderCompilationDiagnostics(const ShaderCompilation& compilation);

class ShaderCompilationError : public std::runtime_error
{
public:
    explicit ShaderCompilationError(ShaderCompilation compilationToReport);

    const ShaderCompilation& compilation() const;

private:
    ShaderCompilation reported;
};

// Process-wide; while on, a compile with warnings throws ShaderCompilationError
// after the handler has run. Starts as EACP_SHADER_WARNINGS_AS_ERRORS.
void setShaderWarningsAsErrors(bool warningsAreErrors);
bool getShaderWarningsAsErrors();

namespace Detail
{
ShaderCompilation makeShaderCompilation(const ShaderSource& source,
                                        std::string_view compiler,
                                        const CompilationInfo& info,
                                        bool isPrecompiled = false);

void handleShaderCompilation(const ShaderCompilation& compilation);

bool hasWarningsAndNoErrors(const ShaderCompilation& compilation);

// May throw: call only from a plain C++ frame with no lock held.
void reportShaderCompilation(const ShaderCompilation& compilation);

bool readShaderWarningsAsErrorsFromEnvironment();
} // namespace Detail
} // namespace eacp::GPU
