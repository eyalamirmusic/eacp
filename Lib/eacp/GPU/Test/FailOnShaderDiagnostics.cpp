#include "FailOnShaderDiagnostics.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Utils/Console.h>

#include <cstdlib>

namespace eacp::GPU::TestSupport
{
namespace
{
constexpr auto shaderDiagnosticsExitCode = 3;

struct ExpectedDiagnosticsState
{
    Threads::Mutex mutex;
    int openScopes = 0;
    Vector<ShaderCompilation> compilations;
    Vector<std::uint64_t> handlerThreads;
};

ExpectedDiagnosticsState& getExpectedDiagnosticsState()
{
    static auto state = ExpectedDiagnosticsState {};
    return state;
}

bool recordIfExpected(const ShaderCompilation& compilation)
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = Threads::ScopedLock {state.mutex};

    if (state.openScopes == 0)
        return false;

    state.compilations.add(compilation);
    state.handlerThreads.add(Threads::currentThreadId());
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
    auto lock = Threads::ScopedLock {state.mutex};

    if (state.openScopes++ > 0)
        return;

    state.compilations.clear();
    state.handlerThreads.clear();
}

ExpectedShaderDiagnostics::~ExpectedShaderDiagnostics()
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = Threads::ScopedLock {state.mutex};
    --state.openScopes;
}

Vector<ShaderCompilation> ExpectedShaderDiagnostics::getCompilations() const
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = Threads::ScopedLock {state.mutex};
    return state.compilations;
}

Vector<std::uint64_t> ExpectedShaderDiagnostics::getHandlerThreads() const
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = Threads::ScopedLock {state.mutex};
    return state.handlerThreads;
}

bool hasCompilerDiagnostics(const ShaderCompilation& compilation)
{
    if (compilation.compiler.empty())
        return false;

    return compilation.info.hasErrors() || compilation.info.hasWarnings();
}
} // namespace eacp::GPU::TestSupport
