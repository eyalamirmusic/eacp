#include "PrecompiledShaders.h"
#include "PrecompiledD3D12.h"
#include "ShaderSource.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace eacp::GPU::Precompiled
{
namespace
{
using PrecompiledBytes = Vector<std::uint8_t>;

struct PrecompiledState
{
    Threads::Mutex mutex;
    std::map<std::string, std::unique_ptr<PrecompiledBytes>, std::less<>> injected;
    std::vector<std::unique_ptr<PrecompiledBytes>> retired;
    std::set<std::string, std::less<>> reported;
    std::uint64_t generation = 0;
};

PrecompiledState& precompiledState()
{
    static auto instance = PrecompiledState {};
    return instance;
}
} // namespace

ResEmbed::DataView find(std::string_view resourceName)
{
    {
        auto& s = precompiledState();
        auto lock = Threads::ScopedLock(s.mutex);

        if (auto found = s.injected.find(resourceName); found != s.injected.end())
            return ResEmbed::View {found->second->data(), found->second->getSize()};
    }

    return ResEmbed::get(std::string(resourceName), std::string(resourceCategory));
}

void setForTesting(std::string resourceName, Vector<std::uint8_t> bytes)
{
    auto& s = precompiledState();
    auto lock = Threads::ScopedLock(s.mutex);

    auto& slot = s.injected[std::move(resourceName)];

    if (slot != nullptr)
        s.retired.push_back(std::move(slot));

    slot = std::make_unique<PrecompiledBytes>(std::move(bytes));
    ++s.generation;
}

void clearForTesting()
{
    auto& s = precompiledState();
    auto lock = Threads::ScopedLock(s.mutex);

    for (auto& [name, bytes]: s.injected)
        s.retired.push_back(std::move(bytes));

    s.injected.clear();
    ++s.generation;
}

std::uint64_t configurationGeneration()
{
    auto& s = precompiledState();
    auto lock = Threads::ScopedLock(s.mutex);
    return s.generation;
}

bool isDeclared(const ShaderSource& source)
{
    return !source.name.empty() && !find(declarationName(source.name)).empty();
}

// ResEmbed::get leaves an empty entry behind for every name it missed, so the
// category is non-empty after a single lookup; only a real resource counts.
int embeddedCount()
{
    auto count = 0;

    for (const auto& [name, view]:
         ResEmbed::getCategory(std::string(resourceCategory)))
        if (!view.empty() && !name.ends_with(declarationSuffix))
            ++count;

    return count;
}

bool embedsDxil()
{
    const auto isDxil = [](std::string_view name)
    {
        return name.ends_with(vertexDxilSuffix) || name.ends_with(pixelDxilSuffix)
               || name.ends_with(computeDxilSuffix);
    };

    for (const auto& [name, view]:
         ResEmbed::getCategory(std::string(resourceCategory)))
        if (!view.empty() && isDxil(name))
            return true;

    return false;
}

bool hasD3D12Blobs(const ShaderSource& source)
{
    const auto key = keyFor(source);

    auto stages = Vector<ShaderStage> {ShaderStage::Compute};

    if (!source.isCompute())
    {
        stages = {ShaderStage::Vertex};

        if (source.hasFragment())
            stages.add(ShaderStage::Fragment);
    }

    const auto hasEvery = [&](D3D12Format format)
    {
        return std::ranges::all_of(
            stages,
            [&](ShaderStage stage)
            {
                return !find(resourceName(key, d3d12Suffix(format, stage))).empty();
            });
    };

    return hasEvery(D3D12Format::dxbc) || hasEvery(D3D12Format::dxil);
}

void reportNotUsed(std::string_view resourceName,
                   std::string_view reason,
                   std::string_view instead)
{
    {
        auto& s = precompiledState();
        auto lock = Threads::ScopedLock(s.mutex);

        if (!s.reported.emplace(resourceName).second)
            return;
    }

    LOG("GPU: precompiled shader ",
        resourceName,
        " not used (",
        reason,
        "); ",
        instead);
}

void reportMiss(std::string_view resourceName, std::string_view reason)
{
    reportNotUsed(resourceName, reason, "compiling from source");
}

void reportMissIfDeclared(const ShaderSource& source, std::string_view resourceName)
{
    if (!isDeclared(source))
        return;

    reportMiss(resourceName,
               Strings::concat("not embedded, though ",
                               source.name,
                               " is precompiled: a stale build, or a variant no "
                               "shader set visits"));
}

void reportVariantMissIfDeclared(const ShaderSource& source,
                                 std::string_view resourceName,
                                 const PipelineConstants& constants)
{
    if (!isDeclared(source))
        return;

    auto defines = std::string {};

    for (const auto& define: hlslDefinesFor(constants))
        defines += Strings::concat(
            defines.empty() ? "" : " ", define.name, "=", define.value);

    reportMiss(resourceName,
               Strings::concat("not embedded, though ",
                               source.name,
                               " is precompiled: no shader set lists its "
                               "override values ",
                               defines,
                               " (visitWithOverrides)"));
}
} // namespace eacp::GPU::Precompiled
