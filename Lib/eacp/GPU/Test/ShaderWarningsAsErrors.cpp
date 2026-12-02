#include "ShaderWarningsAsErrors.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/ThreadUtils.h>

namespace eacp::GPU::TestSupport
{
namespace
{
struct ExpectedDiagnosticsState
{
    Threads::Mutex mutex;
    int openScopes = 0;
    bool warningsWereErrors = false;
    Vector<ShaderCompilation> compilations;
    Vector<std::uint64_t> handlerThreads;
};

ExpectedDiagnosticsState& getExpectedDiagnosticsState()
{
    static auto state = ExpectedDiagnosticsState {};
    return state;
}

void recordCompilation(const ShaderCompilation& compilation)
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = Threads::ScopedLock {state.mutex};
    state.compilations.add(compilation);
    state.handlerThreads.add(Threads::currentThreadId());
}

[[maybe_unused]] const bool areWarningsErrors =
    (setShaderWarningsAsErrors(true), true);
} // namespace

ExpectedShaderDiagnostics::ExpectedShaderDiagnostics()
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = Threads::ScopedLock {state.mutex};

    if (state.openScopes++ > 0)
        return;

    state.compilations.clear();
    state.handlerThreads.clear();
    state.warningsWereErrors = getShaderWarningsAsErrors();
    setShaderWarningsAsErrors(false);
    setShaderCompilationHandler(recordCompilation);
}

ExpectedShaderDiagnostics::~ExpectedShaderDiagnostics()
{
    auto& state = getExpectedDiagnosticsState();
    auto lock = Threads::ScopedLock {state.mutex};

    if (--state.openScopes > 0)
        return;

    setShaderCompilationHandler({});
    setShaderWarningsAsErrors(state.warningsWereErrors);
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
} // namespace eacp::GPU::TestSupport
