#include "ShaderCompilation.h"

#include "PrecompiledNames.h"
#include "ShaderSource.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Strings.h>

#include <atomic>
#include <utility>

namespace eacp::GPU
{
namespace
{
constexpr auto warningsAsErrorsVariable = "EACP_SHADER_WARNINGS_AS_ERRORS";

struct HandlerSlot
{
    Threads::Mutex mutex;
    ShaderCompilationHandler handler = printShaderCompilationDiagnostics;
};

HandlerSlot& getHandlerSlot()
{
    static auto slot = HandlerSlot {};
    return slot;
}

ShaderCompilationHandler copyHandler()
{
    auto& slot = getHandlerSlot();
    auto lock = Threads::ScopedLock {slot.mutex};
    return slot.handler;
}

std::atomic<bool>& getWarningsAsErrors()
{
    static auto warningsAreErrors =
        std::atomic<bool> {Detail::readShaderWarningsAsErrorsFromEnvironment()};
    return warningsAreErrors;
}

bool isWarningOrError(const CompilationMessage& message)
{
    return message.type != CompilationMessageType::Info;
}

std::string describeCompilerOf(const ShaderCompilation& compilation)
{
    if (compilation.compiler.empty())
        return "no compiler ran";

    return compilation.compiler;
}

std::string describeShaderCompilationError(const ShaderCompilation& compilation)
{
    return Strings::concat(compilation.shaderName,
                           " compiled with warnings, which are errors here:\n",
                           describeShaderCompilationDiagnostics(compilation));
}

bool isEnabledFlag(std::string_view value)
{
    return value == "1" || Strings::toLower(value) == "true";
}
} // namespace

void printShaderCompilationDiagnostics(const ShaderCompilation& compilation)
{
    if (compilation.info.hasErrors() || compilation.info.hasWarnings())
        Console::printError(describeShaderCompilationDiagnostics(compilation));
}

void setShaderCompilationHandler(ShaderCompilationHandler handler)
{
    if (!handler)
        handler = printShaderCompilationDiagnostics;

    auto& slot = getHandlerSlot();
    auto lock = Threads::ScopedLock {slot.mutex};
    slot.handler = std::move(handler);
}

std::string
    describeShaderCompilationDiagnostics(const ShaderCompilation& compilation)
{
    auto lines = Vector<std::string> {};

    for (const auto& message: compilation.info.messages)
        if (isWarningOrError(message))
            lines.add(Strings::concat(compilation.shaderName,
                                      " (",
                                      describeCompilerOf(compilation),
                                      "): ",
                                      message.describe()));

    return Strings::join(lines, "\n");
}

ShaderCompilationError::ShaderCompilationError(ShaderCompilation compilationToReport)
    : std::runtime_error(describeShaderCompilationError(compilationToReport))
    , reported(std::move(compilationToReport))
{
}

const ShaderCompilation& ShaderCompilationError::compilation() const
{
    return reported;
}

void setShaderWarningsAsErrors(bool warningsAreErrors)
{
    getWarningsAsErrors() = warningsAreErrors;
}

bool getShaderWarningsAsErrors()
{
    return getWarningsAsErrors();
}

namespace Detail
{
ShaderCompilation makeShaderCompilation(const ShaderSource& source,
                                        std::string_view compiler,
                                        const CompilationInfo& info,
                                        bool isPrecompiled)
{
    auto compilation = ShaderCompilation {};
    compilation.shaderName = source.name;

    if (compilation.shaderName.empty())
        compilation.shaderName = "shader " + Precompiled::keyFor(source);

    compilation.info = info;
    compilation.compiler = compiler;
    compilation.isPrecompiled = isPrecompiled;
    return compilation;
}

void handleShaderCompilation(const ShaderCompilation& compilation)
{
    copyHandler()(compilation);
}

bool hasWarningsAndNoErrors(const ShaderCompilation& compilation)
{
    return !compilation.compiler.empty() && !compilation.info.hasErrors()
           && compilation.info.hasWarnings();
}

void reportShaderCompilation(const ShaderCompilation& compilation)
{
    handleShaderCompilation(compilation);

    if (getShaderWarningsAsErrors() && hasWarningsAndNoErrors(compilation))
        throw ShaderCompilationError(compilation);
}

bool readShaderWarningsAsErrorsFromEnvironment()
{
    return isEnabledFlag(getEnvValue(warningsAsErrorsVariable));
}
} // namespace Detail
} // namespace eacp::GPU
