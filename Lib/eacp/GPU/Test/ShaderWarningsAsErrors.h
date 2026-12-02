#pragma once

#include <eacp/Core/Utils/Containers.h>
#include <eacp/GPU/Shader/ShaderCompilation.h>

#include <cstdint>

namespace eacp::GPU::TestSupport
{
// For a case that compiles a broken or warned shader on purpose: while one is
// alive, warnings are not errors and every compilation is recorded here
// instead of reaching the default handler. The outermost one puts back the
// default handler and the policy it found.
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
} // namespace eacp::GPU::TestSupport
