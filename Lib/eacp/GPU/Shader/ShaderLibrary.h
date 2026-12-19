#pragma once

#include "../Common.h"

#include "CompilationInfo.h"
#include "PipelineConstants.h"
#include "ShaderSource.h"

namespace eacp::GPU
{
class Device;

class ShaderLibrary
{
public:
    // Throws ShaderCompilationError for a compile that warned while
    // setShaderWarningsAsErrors is on.
    ShaderLibrary(Device& device, const ShaderSource& source);

    const std::string& vertexEntry() const;
    const std::string& fragmentEntry() const;
    const std::string& computeEntry() const;

    bool hasFragment() const;

    ThreadGroupShape threadGroupShape() const;

    bool isValid() const;

    // An invalid library always holds an error; empty for a precompiled one.
    const CompilationInfo& compilationInfo() const;

    // On D3D, compiles the variant for `constants` now if no pipeline has yet.
    CompilationInfo compilationInfo(const PipelineConstants& constants) const;

    bool isPrecompiled() const;

    // On D3D, loads or compiles the variant for `constants` now if no pipeline
    // has yet.
    bool isPrecompiled(const PipelineConstants& constants) const;

    bool hasPipelineConstants() const;

    void* nativeLibrary() const;

    // On D3D, the variant for `constants`, built on first use and kept for the
    // library's life; null when it does not compile.
    void* nativeLibrary(const PipelineConstants& constants) const;

private:
    std::string vertexEntryName;
    std::string fragmentEntryName;
    std::string computeEntryName;
    ThreadGroupShape groupShape;
    bool pipelineConstants = false;
    CompilationInfo compilation;

    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
