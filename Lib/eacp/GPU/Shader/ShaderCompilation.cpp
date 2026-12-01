#include "ShaderCompilation.h"

#include "PrecompiledNames.h"
#include "ShaderSource.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Strings.h>

#include <utility>

namespace eacp::GPU
{
namespace
{
struct HandlerSlot
{
    Threads::Mutex mutex;
    ShaderCompilationHandler handler;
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

bool isWarningOrError(const CompilationMessage& message)
{
    return message.type != CompilationMessageType::Info;
}

std::string describeCompilerOf(const ShaderCompilation& compilation)
{
    if (compilation.compiler.empty())
        return "no compiler ran";

    return std::string {compilation.compiler};
}

void printShaderCompilationDiagnostics(const ShaderCompilation& compilation)
{
    if (compilation.info.hasErrors() || compilation.info.hasWarnings())
        Console::printError(describeShaderCompilationDiagnostics(compilation));
}
} // namespace

void setShaderCompilationHandler(ShaderCompilationHandler handler)
{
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
    if (auto handler = copyHandler())
    {
        handler(compilation);
        return;
    }

    printShaderCompilationDiagnostics(compilation);
}
} // namespace Detail
} // namespace eacp::GPU
