#include "FailOnShaderDiagnostics.h"

#include <eacp/Core/Utils/Console.h>

#include <cstdlib>
#include <mutex>

namespace eacp::GPU::TestSupport
{
namespace
{
constexpr auto shaderDiagnosticsExitCode = 3;

struct ExpectedDiagnosticsState
{
    std::mutex mutex;
    int openScopes = 0;
    Vector<ShaderCompilation> compilations;
    Vector<std::thread::id> handlerThreads;
};

ExpectedDiagnosticsState& getExpectedDiagnosticsState()
{
    static auto state = ExpectedDiagnosticsState {};
    return state;
}

bool recordIfExpected(const ShaderCompilation& compilation)
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = std::lock_guard {state.mutex};

    if (state.openScopes == 0)
        return false;

    state.compilations.add(compilation);
    state.handlerThreads.add(std::this_thread::get_id());
    return true;
}

void failOnShaderDiagnostics(const ShaderCompilation& compilation)
{
    if (recordIfExpected(compilation) || !hasCompilerDiagnostics(compilation))
        return;

    Console::printError(describeShaderCompilationDiagnostics(compilation));
    Console::printError("A shader compiled with a warning or an error, which eacp's "
                        "tests and examples do not allow; ending the process.");
    std::_Exit(shaderDiagnosticsExitCode);
}

[[maybe_unused]] const bool isHandlerInstalled =
    (setShaderCompilationHandler(failOnShaderDiagnostics), true);
} // namespace

ExpectedShaderDiagnostics::ExpectedShaderDiagnostics()
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = std::lock_guard {state.mutex};

    if (state.openScopes++ > 0)
        return;

    state.compilations.clear();
    state.handlerThreads.clear();
}

ExpectedShaderDiagnostics::~ExpectedShaderDiagnostics()
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = std::lock_guard {state.mutex};
    --state.openScopes;
}

Vector<ShaderCompilation> ExpectedShaderDiagnostics::getCompilations() const
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = std::lock_guard {state.mutex};
    return state.compilations;
}

Vector<std::thread::id> ExpectedShaderDiagnostics::getHandlerThreads() const
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = std::lock_guard {state.mutex};
    return state.handlerThreads;
}

bool hasCompilerDiagnostics(const ShaderCompilation& compilation)
{
    if (compilation.compiler.empty())
        return false;

    return compilation.info.hasErrors() || compilation.info.hasWarnings();
}
} // namespace eacp::GPU::TestSupport
