#include <eacp/Core/Utils/WinInclude.h>

#include "ShaderLibrary.h"

#include "../Device/Device.h"
#include "../Windows/D3D12Types.h"
#include "DxcCompiler-Windows.h"
#include "FxcFlags-Windows.h"
#include "PrecompiledD3D12.h"
#include "PrecompiledShaders.h"
#include "ShaderCompilation.h"
#include "ShaderSource.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Strings.h>

#include <d3dcompiler.h>

#include <winrt/base.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>

// Windows/D3D12 backend. Compiles the HLSL source with FXC into vertex/pixel
// (or compute) bytecode; D3D12 consumes the blobs directly at pipeline
// creation, so no shader objects exist at this level. SM 5.0 DXBC remains
// valid input for D3D12 pipelines, which keeps the hand-written HLSL in tests
// and examples working unchanged. A precompiled library is FXC's DXBC or
// DXC's DXIL, compiled by the same calls at build time and copied into a blob
// here. With Dxc::Options::enabled the source goes to DXC instead, as SM 6.0
// DXIL in the same blobs (Dxc.h). A source that traces rays
// (ShaderSource::usesRayQueries, or HLSL declaring a RayQuery) is the
// exception: DXC at Shader Model 6.5 or nothing, and only precompiled DXIL.

namespace eacp::GPU
{
namespace
{
using DxcCompiler = std::shared_ptr<const Dxc::Detail::Compiler>;

struct StageTarget
{
    const char* fxc;
    std::string_view dxc;
    ShaderStage stage;
};

constexpr auto vertexTarget =
    StageTarget {"vs_5_0", Dxc::Detail::vertexProfile, ShaderStage::Vertex};
constexpr auto pixelTarget =
    StageTarget {"ps_5_0", Dxc::Detail::pixelProfile, ShaderStage::Fragment};
constexpr auto computeTarget =
    StageTarget {"cs_5_0", Dxc::Detail::computeProfile, ShaderStage::Compute};

// A source that traces rays compiles through DXC alone, at Shader Model 6.5.
StageTarget targetFor(const StageTarget& target, bool rayQueries)
{
    if (!rayQueries)
        return target;

    return {target.fxc, Dxc::Detail::profileFor(target.stage, true), target.stage};
}

bool tracesRays(const ShaderSource& source)
{
    return source.usesRayQueries || Dxc::Detail::declaresRayQuery(source.source);
}

// Why a source that traces rays cannot be compiled here, or nothing when it
// can: DXC in use, on a device with DXR 1.1 and Shader Model 6.5 whose ray
// queries are trusted.
std::optional<std::string> rayQueryRefusal(const ShaderSource& source,
                                           const DxcCompiler& dxc)
{
    const auto name =
        source.name.empty() ? std::string {"a hand-written shader"} : source.name;

    if (!getD3D12Shared().supportsRayQueries())
        return Strings::concat(name,
                               " traces rays, and this D3D12 device has no ray "
                               "queries (DXR tier 1.1 and Shader Model 6.5, on "
                               "a driver other than WARP): "
                               "Device::supportsRayQueries() is false");

    if (dxc != nullptr)
        return std::nullopt;

    const auto status = Dxc::status();
    auto why = std::string {Dxc::stateName(status.state)};

    if (!status.error.empty())
        why = Strings::concat(why, ": ", status.error);

    return Strings::concat(name,
                           " traces rays, which D3D12 compiles only through DXC "
                           "at Shader Model 6.5, never FXC, and DXC is not in "
                           "use (",
                           why,
                           "). Enable it first, with "
                           "Dxc::enableFromOnlineResource()");
}

std::string_view getCompilerName(const DxcCompiler& dxc)
{
    if (dxc != nullptr)
        return "DXC";

    return "FXC";
}

std::string fxcLogOf(ID3DBlob* errors)
{
    if (errors == nullptr || errors->GetBufferSize() == 0)
        return {};

    const auto* text = static_cast<const char*>(errors->GetBufferPointer());
    auto length = errors->GetBufferSize();

    while (length > 0 && text[length - 1] == '\0')
        --length;

    return {text, length};
}

winrt::com_ptr<ID3DBlob> compileWithFxc(const std::string& source,
                                        const std::string& entry,
                                        const StageTarget& target,
                                        const Vector<ShaderDefine>& defines,
                                        CompilationInfo& messages)
{
    winrt::com_ptr<ID3DBlob> code;
    winrt::com_ptr<ID3DBlob> errors;

    auto macros = Vector<D3D_SHADER_MACRO> {};

    for (const auto& define: defines)
        macros.add({define.name.c_str(), define.value.c_str()});

    macros.add({nullptr, nullptr});

    auto hr = D3DCompile(source.data(),
                         source.size(),
                         nullptr,
                         macros.data(),
                         nullptr,
                         entry.c_str(),
                         target.fxc,
                         Fxc::compileFlags(Fxc::getOptimization()),
                         0,
                         code.put(),
                         errors.put());

    const auto log = fxcLogOf(errors.get());
    messages.append(parseFxcLog({log, target.stage, FAILED(hr)}));

    if (FAILED(hr))
    {
        if (!messages.hasErrors())
            messages.add(CompilationMessageType::Error,
                         Strings::format("D3DCompile failed (0x{:08X})",
                                         static_cast<unsigned>(hr)),
                         target.stage);

        return nullptr;
    }

    return code;
}

winrt::com_ptr<ID3DBlob> compileStage(const DxcCompiler& dxc,
                                      const std::string& source,
                                      const std::string& entry,
                                      const StageTarget& target,
                                      const Vector<ShaderDefine>& defines,
                                      CompilationInfo& messages)
{
    if (dxc != nullptr)
        return Dxc::Detail::compile(
            *dxc, source, entry, target.dxc, target.stage, defines, messages);

    return compileWithFxc(source, entry, target, defines, messages);
}

// A library's source for one set of pipeline constants: loaded from the blobs
// a shader set listed that set for, or compiled once more, and what compiling
// it said.
struct D3D12ProgramVariant
{
    PipelineConstants constants;
    D3D12ShaderProgram program;
    CompilationInfo compilation;
    bool precompiled = false;
};

winrt::com_ptr<ID3DBlob> copyToBlob(const ResEmbed::DataView& bytes)
{
    winrt::com_ptr<ID3DBlob> blob;

    if (FAILED(D3DCreateBlob(bytes.size(), blob.put())))
        return nullptr;

    std::memcpy(blob->GetBufferPointer(), bytes.data(), bytes.size());
    return blob;
}

using Precompiled::D3D12Format;

Vector<ShaderStage> stagesOf(const ShaderSource& source)
{
    if (source.isCompute())
        return {ShaderStage::Compute};

    if (source.hasFragment())
        return {ShaderStage::Vertex, ShaderStage::Fragment};

    return {ShaderStage::Vertex};
}

winrt::com_ptr<ID3DBlob>& bytecodeOf(D3D12ShaderProgram& program, ShaderStage stage)
{
    switch (stage)
    {
        case ShaderStage::Vertex:
            return program.vertexBytecode;
        case ShaderStage::Fragment:
            return program.pixelBytecode;
        case ShaderStage::Compute:
            break;
    }

    return program.computeBytecode;
}

struct EmbeddedStage
{
    ShaderStage stage;
    std::string name;
    ResEmbed::DataView bytes;
};

struct Rejection
{
    std::string name;
    std::string reason;
};

// One format's blobs for every stage the source has, as far as they are
// embedded.
struct EmbeddedFormat
{
    EmbeddedFormat(D3D12Format formatToUse,
                   const std::string& key,
                   const ShaderSource& source)
        : format(formatToUse)
    {
        for (auto stage: stagesOf(source))
        {
            auto name = Precompiled::resourceName(
                key, Precompiled::d3d12Suffix(format, stage));
            auto bytes = Precompiled::find(name);
            stages.add({stage, std::move(name), bytes});
        }
    }

    bool isComplete() const
    {
        return !discarded
               && std::ranges::all_of(stages,
                                      [](const EmbeddedStage& embedded)
                                      { return !embedded.bytes.empty(); });
    }

    const std::string& firstMissing() const
    {
        for (const auto& embedded: stages)
            if (embedded.bytes.empty())
                return embedded.name;

        return stages.front().name;
    }

    // D3D12 only looks at the bytes when a pipeline is created, so the
    // container is read here, which is what catches a damaged blob, or one of
    // the other format, in time to try the next.
    std::optional<Rejection> loadInto(D3D12ShaderProgram& program) const
    {
        for (const auto& embedded: stages)
        {
            const auto found = Precompiled::containerFormat(embedded.bytes.data(),
                                                            embedded.bytes.size());

            if (!found)
                return Rejection {embedded.name,
                                  "it is not a DXBC or DXIL container"};

            if (*found != format)
                return Rejection {embedded.name,
                                  Strings::concat("it holds ",
                                                  Precompiled::formatName(*found),
                                                  ", not ",
                                                  Precompiled::formatName(format))};

            auto& bytecode = bytecodeOf(program, embedded.stage);
            bytecode = copyToBlob(embedded.bytes);

            if (bytecode == nullptr)
                return Rejection {embedded.name, "D3DCreateBlob failed"};
        }

        return std::nullopt;
    }

    D3D12Format format;
    Vector<EmbeddedStage> stages;
    bool discarded = false;
};

void reportLoadedFormat(D3D12Format format, bool shaderModel6, D3D12Format preferred)
{
    static constinit auto reported = std::array<Logging::OnceFlag, 2> {};

    if (!reported[static_cast<std::size_t>(format)].claim())
        return;

    if (!shaderModel6)
    {
        LOG("GPU: loading precompiled ",
            Precompiled::formatName(format),
            " (the device has no Shader Model 6.0)");
        return;
    }

    LOG("GPU: loading precompiled ",
        Precompiled::formatName(format),
        " (the device supports Shader Model 6.0; ",
        Precompiled::formatName(preferred),
        " preferred)");
}

std::string_view insteadOf(std::optional<D3D12Format> next)
{
    if (!next)
        return "compiling from source";

    return *next == D3D12Format::dxil ? "loading DXIL instead"
                                      : "loading DXBC instead";
}
} // namespace

struct ShaderLibrary::Native
{
    // The device is taken through its locked reference rather than from
    // `device`, whose queue and device pointer the main thread replaces
    // unlocked when it recovers from device loss: a ShaderWarmUp builds
    // libraries on its worker.
    Native(Device&, const ShaderSource& source, CompilationInfo& messages)
        : d3dDevice(getD3D12Shared().deviceReference())
    {
        if (d3dDevice == nullptr)
        {
            messages.add(CompilationMessageType::Error,
                         "there is no D3D12 device to compile the library on");
            return;
        }

        // An empty source is a build something declined to make, and whatever
        // declined it has already said why - see ComputeProgram::prepare. There
        // is nothing here to compile and nothing for FXC to log.
        if (source.source.empty())
        {
            messages.add(CompilationMessageType::Error,
                         "the source is empty: what built it declined to");
            return;
        }

        if (source.hasPipelineConstants)
            specializable = source;

        sourceKey = Precompiled::keyFor(source);
        rayQueries = tracesRays(source);
        shaderModel6 = rayQueries
                           ? Dxc::Detail::supportsRayQueries(d3dDevice.get())
                           : Dxc::Detail::supportsShaderModel6(d3dDevice.get());
        preferred = Precompiled::getPreferredFormat();
        precompiled = loadPrecompiled(source, sourceKey, program, {});

        if (precompiled)
            return;

        const auto dxc = Dxc::Detail::compilerFor(d3dDevice.get());
        program = compileProgram(dxc, source, {}, messages);
        compiler = getCompilerName(dxc);
    }

    D3D12ShaderProgram compileProgram(const DxcCompiler& dxc,
                                      const ShaderSource& source,
                                      const Vector<ShaderDefine>& defines,
                                      CompilationInfo& messages) const
    {
        auto compiled = D3D12ShaderProgram {};

        if (rayQueries)
        {
            if (const auto refusal = rayQueryRefusal(source, dxc))
            {
                LOG("GPU: ", *refusal);
                messages.add(CompilationMessageType::Error, *refusal);
                return compiled;
            }
        }

        if (source.isCompute())
        {
            compiled.computeBytecode =
                compileStage(dxc,
                             source.source,
                             source.computeEntry,
                             targetFor(computeTarget, rayQueries),
                             defines,
                             messages);
            return compiled;
        }

        compiled.vertexBytecode = compileStage(dxc,
                                               source.source,
                                               source.vertexEntry,
                                               targetFor(vertexTarget, rayQueries),
                                               defines,
                                               messages);

        if (source.hasFragment())
            compiled.pixelBytecode = compileStage(dxc,
                                                  source.source,
                                                  source.fragmentEntry,
                                                  targetFor(pixelTarget, rayQueries),
                                                  defines,
                                                  messages);

        return compiled;
    }

    // FXC has no specialisation: each set of constants is the blobs a shader
    // set listed it for (ShaderSetDefinition::visitWithOverrides), or else the
    // source compiled again with their macros defined, once, and kept with
    // what compiling it said. The empty set is the library as compiled or
    // precompiled, and has no variant. The handler sees a compiled variant
    // once the lock is released; it never throws, since a variant is made
    // from inside pipeline creation and compilationInfo().
    const D3D12ProgramVariant* variantFor(const PipelineConstants& constants) const
    {
        if (constants.isEmpty() || !specializable.has_value())
            return nullptr;

        auto lock = Threads::ScopedLock {variantsLock};

        for (const auto& variant: variants)
            if (variant->constants == constants)
                return variant.get();

        auto& variant = variants.createNew();
        variant.constants = constants;
        variant.precompiled =
            loadPrecompiled(*specializable,
                            Precompiled::variantKeyFor(sourceKey, constants),
                            variant.program,
                            constants);

        if (variant.precompiled)
            return &variant;

        const auto dxc = Dxc::Detail::compilerFor(d3dDevice.get());
        variant.program = compileProgram(
            dxc, *specializable, hlslDefinesFor(constants), variant.compilation);
        const auto compiled = Detail::makeShaderCompilation(
            *specializable, getCompilerName(dxc), variant.compilation);
        lock.unlock();

        Detail::handleShaderCompilation(compiled);
        return &variant;
    }

    const D3D12ShaderProgram* programFor(const PipelineConstants& constants) const
    {
        if (const auto* variant = variantFor(constants))
            return &variant->program;

        return &program;
    }

    // Loads into `into` the blobs under `key` - the source's own, or one set
    // of constants' variant key - in the format the device takes
    // (Precompiled::chooseFormat) when every stage of it is embedded, trying
    // the other when one will not load, and says whether one did; when not,
    // the source is compiled instead. Asks the device, never DXC, so a library
    // that loads a blob never makes the DXC locator run.
    bool loadPrecompiled(const ShaderSource& source,
                         const std::string& key,
                         D3D12ShaderProgram& into,
                         const PipelineConstants& constants) const
    {
        auto dxil = EmbeddedFormat {D3D12Format::dxil, key, source};
        auto dxbc = EmbeddedFormat {D3D12Format::dxbc, key, source};

        // FXC cannot have compiled a ray query, so a DXBC blob under its key is
        // never taken; shaderModel6 is then whether the device has ray queries,
        // which the Shader Model 6.5 DXIL needs.
        dxbc.discarded = rayQueries;

        const auto choose = [&]
        {
            return Precompiled::chooseFormat(
                shaderModel6, dxil.isComplete(), dxbc.isComplete(), preferred);
        };

        if (!shaderModel6 && dxil.isComplete() && !dxbc.isComplete())
            Precompiled::reportNotUsed(dxil.stages.front().name,
                                       rayQueries
                                           ? "its ray queries need DXR tier 1.1 "
                                             "and Shader Model 6.5, which the "
                                             "D3D12 device does not support"
                                           : "DXIL needs Shader Model 6.0, which "
                                             "the D3D12 device does not support",
                                       "compiling from source");

        auto rejection = std::optional<Rejection> {};

        while (const auto format = choose())
        {
            auto& candidate = *format == D3D12Format::dxil ? dxil : dxbc;
            auto loaded = D3D12ShaderProgram {};
            rejection = candidate.loadInto(loaded);

            if (!rejection)
            {
                reportLoadedFormat(*format, shaderModel6, preferred);
                into = std::move(loaded);
                return true;
            }

            candidate.discarded = true;

            if (const auto next = choose())
                Precompiled::reportNotUsed(
                    rejection->name, rejection->reason, insteadOf(next));
        }

        const auto& missing = rayQueries ? dxil.firstMissing() : dxbc.firstMissing();

        if (rejection)
            Precompiled::reportMiss(rejection->name, rejection->reason);
        else if (constants.isEmpty())
            Precompiled::reportMissIfDeclared(source, missing);
        else
            Precompiled::reportVariantMissIfDeclared(source, missing, constants);

        return false;
    }

    winrt::com_ptr<ID3D12Device> d3dDevice;
    D3D12ShaderProgram program;
    bool precompiled = false;
    std::string_view compiler;
    std::string sourceKey;
    bool rayQueries = false;
    bool shaderModel6 = false;
    D3D12Format preferred = D3D12Format::dxil;

    std::optional<ShaderSource> specializable;
    mutable Threads::Mutex variantsLock;
    mutable OwnedVector<D3D12ProgramVariant> variants;
};

ShaderLibrary::ShaderLibrary(Device& device, const ShaderSource& source)
    : vertexEntryName(source.vertexEntry)
    , fragmentEntryName(source.fragmentEntry)
    , computeEntryName(source.computeEntry)
    , groupShape(source.threadGroup)
    , pipelineConstants(source.hasPipelineConstants)
    , impl(device, source, compilation)
{
    Detail::reportShaderCompilation(Detail::makeShaderCompilation(
        source, impl->compiler, compilation, impl->precompiled));
}

void* ShaderLibrary::nativeLibrary(const PipelineConstants& constants) const
{
    return const_cast<D3D12ShaderProgram*>(impl->programFor(constants));
}

CompilationInfo
    ShaderLibrary::compilationInfo(const PipelineConstants& constants) const
{
    if (const auto* variant = impl->variantFor(constants))
        return variant->compilation;

    return compilation;
}

bool ShaderLibrary::isValid() const
{
    if (impl->program.computeBytecode != nullptr)
        return true;

    return impl->program.vertexBytecode != nullptr
           && (!hasFragment() || impl->program.pixelBytecode != nullptr);
}

bool ShaderLibrary::isPrecompiled() const
{
    return impl->precompiled;
}

bool ShaderLibrary::isPrecompiled(const PipelineConstants& constants) const
{
    if (const auto* variant = impl->variantFor(constants))
        return variant->precompiled;

    return isPrecompiled();
}

void* ShaderLibrary::nativeLibrary() const
{
    return const_cast<D3D12ShaderProgram*>(&impl->program);
}
} // namespace eacp::GPU
