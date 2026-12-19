#pragma once

#include <eacp/Core/Utils/Containers.h>
#include <eacp/GPU/Shader/ShaderCompilation.h>

#include <cstdint>

namespace eacp::GPU::TestSupport
{
// While alive, warnings are not errors and compilations are recorded here
// instead of reaching the default handler. Nests.
class ExpectedShaderDiagnostics
{
public:
    ExpectedShaderDiagnostics();
    ~ExpectedShaderDiagnostics();

    ExpectedShaderDiagnostics(const ExpectedShaderDiagnostics&) = delete;
    ExpectedShaderDiagnostics& operator=(const ExpectedShaderDiagnostics&) = delete;

    Vector<ShaderCompilation> getCompilations() const;

    // Threads::currentThreadId() of each handler call, in order.
    Vector<std::uint64_t> getHandlerThreads() const;
};
} // namespace eacp::GPU::TestSupport
