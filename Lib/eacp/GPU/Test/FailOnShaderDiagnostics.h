#pragma once

#include <eacp/Core/Utils/Containers.h>
#include <eacp/GPU/Shader/ShaderCompilation.h>

#include <cstdint>

namespace eacp::GPU::TestSupport
{
// For a case that compiles a broken or warned shader on purpose: while one is
// alive, compilations are recorded here instead of ending the process.
class ExpectedShaderDiagnostics
{
public:
    ExpectedShaderDiagnostics();
    ~ExpectedShaderDiagnostics();

    ExpectedShaderDiagnostics(const ExpectedShaderDiagnostics&) = delete;
    ExpectedShaderDiagnostics& operator=(const ExpectedShaderDiagnostics&) = delete;

    Vector<ShaderCompilation> getCompilations() const;

    // The thread the handler was called on for each compilation, in order, as
    // Threads::currentThreadId() names it.
    Vector<std::uint64_t> getHandlerThreads() const;
};

// Whether a compiler ran and reported a warning or an error: what ends a test
// binary's process when no ExpectedShaderDiagnostics is alive.
bool hasCompilerDiagnostics(const ShaderCompilation& compilation);
} // namespace eacp::GPU::TestSupport
