#pragma once

#include "CompilationInfo.h"

#include <functional>
#include <stdexcept>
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
    std::string compiler;

    bool isPrecompiled = false;
};

using ShaderCompilationHandler = std::function<void(const ShaderCompilation&)>;

// The default handler: each warning and error to stderr, one line per message.
void printShaderCompilationDiagnostics(const ShaderCompilation& compilation);

// Called once for every shader library made, a clean compile included, on the
// thread that made it: the caller of prepare(), or a ShaderWarmUp's worker
// thread for the shaders it warms. The build-time shader tool calls it once per
// blob it compiles. An empty handler puts back the default,
// printShaderCompilationDiagnostics.
void setShaderCompilationHandler(ShaderCompilationHandler handler);

// The default's lines: "<shaderName> (<compiler>): error 7:16 (fragment): text".
std::string
    describeShaderCompilationDiagnostics(const ShaderCompilation& compilation);

// What a compile that succeeded with warnings throws while warnings are errors.
class ShaderCompilationError : public std::runtime_error
{
public:
    explicit ShaderCompilationError(ShaderCompilation compilationToReport);

    const ShaderCompilation& compilation() const;

private:
    ShaderCompilation reported;
};

// Off by default: a warning is handed to the handler and the library is used.
// On, a library that compiled with a warning throws ShaderCompilationError from
// where it was made - Device::makeShaderLibrary, ShaderProgram::prepare,
// ComputeProgram::prepare - after the handler has seen it, and a ShaderWarmUp
// records it as a failure; the build-time shader tool fails its run. A compile
// that failed never throws: its library is invalid and holds the errors, as
// ever. Process-wide; the first value is EACP_SHADER_WARNINGS_AS_ERRORS (1 or
// true turns it on), read once.
void setShaderWarningsAsErrors(bool warningsAreErrors);
bool getShaderWarningsAsErrors();

namespace Detail
{
ShaderCompilation makeShaderCompilation(const ShaderSource& source,
                                        std::string_view compiler,
                                        const CompilationInfo& info,
                                        bool isPrecompiled = false);

// Hands the compilation to the handler and nothing more.
void handleShaderCompilation(const ShaderCompilation& compilation);

// A compiler ran and reported at least one warning and no error: what throws
// while warnings are errors.
bool hasWarningsAndNoErrors(const ShaderCompilation& compilation);

// handleShaderCompilation, then throws ShaderCompilationError while warnings
// are errors and hasWarningsAndNoErrors. Called only from a plain C++ frame,
// with no lock held, once the compiler has returned.
void reportShaderCompilation(const ShaderCompilation& compilation);

// EACP_SHADER_WARNINGS_AS_ERRORS as it reads now.
bool readShaderWarningsAsErrorsFromEnvironment();
} // namespace Detail
} // namespace eacp::GPU
