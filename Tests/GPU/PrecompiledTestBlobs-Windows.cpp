#include "PrecompiledTestBlobs.h"

#include <eacp/Core/Utils/WinInclude.h>
#include <eacp/GPU/Shader/PrecompiledNames.h>

#include <d3dcompiler.h>

#include <winrt/base.h>

namespace eacp::GPU::PrecompiledTestBlobs
{
namespace
{
Vector<std::uint8_t> compileHlslStage(const ShaderSource& source,
                                      const std::string& entry,
                                      const char* target,
                                      const Vector<ShaderDefine>& defines)
{
    winrt::com_ptr<ID3DBlob> code;
    winrt::com_ptr<ID3DBlob> errors;

    auto macros = Vector<D3D_SHADER_MACRO> {};

    for (const auto& define: defines)
        macros.add({define.name.c_str(), define.value.c_str()});

    macros.add({nullptr, nullptr});

    auto hr = D3DCompile(source.source.data(),
                         source.source.size(),
                         nullptr,
                         macros.data(),
                         nullptr,
                         entry.c_str(),
                         target,
                         D3DCOMPILE_ENABLE_STRICTNESS,
                         0,
                         code.put(),
                         errors.put());

    if (FAILED(hr))
        return {};

    return bytesOf(code->GetBufferPointer(), code->GetBufferSize());
}

Resources compileDxbc(const ShaderSource& source, const PipelineConstants& constants)
{
    const auto key =
        Precompiled::variantKeyFor(Precompiled::keyFor(source), constants);
    const auto defines = hlslDefinesFor(constants);
    auto resources = Resources {};

    auto add =
        [&](std::string_view suffix, const std::string& entry, const char* target)
    {
        resources.add({Precompiled::resourceName(key, suffix),
                       compileHlslStage(source, entry, target, defines)});
    };

    if (source.isCompute())
        add(Precompiled::computeDxbcSuffix, source.computeEntry, "cs_5_0");
    else
    {
        add(Precompiled::vertexDxbcSuffix, source.vertexEntry, "vs_5_0");

        if (source.hasFragment())
            add(Precompiled::pixelDxbcSuffix, source.fragmentEntry, "ps_5_0");
    }

    for (const auto& resource: resources)
        if (resource.bytes.empty())
            return {};

    return resources;
}
} // namespace

Vector<std::string> resourceNamesFor(const ShaderSource& source)
{
    const auto key = Precompiled::keyFor(source);

    if (source.isCompute())
        return {Precompiled::resourceName(key, Precompiled::computeDxbcSuffix)};

    auto names = Vector<std::string> {
        Precompiled::resourceName(key, Precompiled::vertexDxbcSuffix)};

    if (source.hasFragment())
        names.add(Precompiled::resourceName(key, Precompiled::pixelDxbcSuffix));

    return names;
}

Resources compileAheadOfTime(const ShaderSource& source)
{
    return compileDxbc(source, {});
}

Resources compileVariantAheadOfTime(const ShaderSource& source,
                                    const PipelineConstants& constants)
{
    return compileDxbc(source, constants);
}
} // namespace eacp::GPU::PrecompiledTestBlobs
