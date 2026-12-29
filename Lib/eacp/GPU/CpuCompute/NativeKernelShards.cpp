#include "NativeKernelShards.h"

#include "NativeKernelEmitter.h"

#include <eacp/Core/App/Args.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Hash.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/Codegen/ShaderSets.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <string_view>
#include <tuple>
#include <utility>

namespace eacp::GPU::CpuCompute
{
namespace
{
constexpr auto shardHeading =
    std::string_view {"// Generated from compute kernels; do not edit.\n"};

std::string describeKernel(const ShaderGraph& graph)
{
    if (!graph.shaderName().empty())
        return graph.shaderName();

    auto slots = Vector<std::string> {};

    auto addSlot = [&](const std::string& name)
    {
        if (!name.empty())
            slots.add(name);
    };

    for (auto slot = 0; slot < graph.storageBuffers().size(); ++slot)
        addSlot(graph.storageBufferName(slot));

    for (auto slot = 0; slot < graph.textureCount(); ++slot)
        addSlot(graph.textureName(slot));

    for (auto slot = 0; slot < graph.uniforms().size(); ++slot)
        addSlot(graph.uniformName(slot));

    if (slots.empty())
        return "unnamed kernel";

    return Strings::format("unnamed kernel ({})", Strings::join(slots, ", "));
}

int getShard(std::string_view key, int shardCount)
{
    auto shard = Hashing::fnv1a64(key) % static_cast<std::uint64_t>(shardCount);
    return static_cast<int>(shard);
}

void writeIfChanged(const FilePath& path, std::string_view text)
{
    if (!Files::exists(path) || Files::readFile(path) != text)
        Files::writeFile(path, text);
}

std::string describeRefusals(const NativeKernelShards& shards)
{
    auto text = std::string {"Kernels the CPU backend has no generated code for:\n"};

    for (const auto& kernel: shards.refused())
        text += Strings::format("\n{}\n    {}\n", kernel.name, kernel.reason);

    if (shards.refused().empty())
        text += "\nnone\n";

    return text;
}

void writeShards(const FilePath& directory,
                 int shardCount,
                 const std::string& setName)
{
    auto shards = NativeKernelShards {setName};
    auto visitor =
        ShaderGraphVisitor {[&](const ShaderGraph& graph) { shards.add(graph); }};

    for (const auto* set: ShaderSets::registered())
        set->run(visitor);

    auto sources = shards.sources(shardCount);

    for (auto shard = 0; shard < shardCount; ++shard)
        writeIfChanged(directory / Strings::format("Kernels{}.cpp", shard),
                       sources[shard]);

    writeIfChanged(directory / "KernelRegistrations.cpp",
                   shards.registrationSource());

    auto report = directory / "InterpretedKernels.txt";
    writeIfChanged(report, describeRefusals(shards));

    auto summary = Strings::format("CPU kernels: {} generated, {} interpreted",
                                   shards.generatedCount(),
                                   shards.refused().size());

    if (!shards.refused().empty())
        summary += Strings::format(" (see {})", report.str());

    Console::print(summary);
}
} // namespace

NativeKernelShards::NativeKernelShards(std::string setNameToUse)
    : setName(std::move(setNameToUse))
{
}

void NativeKernelShards::add(const ShaderGraph& graph)
{
    if (!graph.isCompute())
        return;

    auto name = describeKernel(graph);
    auto [source, identity] = emitExportedNativeKernel(graph, setName);

    if (!source.isValid())
    {
        addRefusal({name, source.reason});
        return;
    }

    auto known = std::ranges::find(kernels, source.text, &ShardedKernel::text);

    if (known == kernels.end())
        kernels.add({name, source.text, identity});
    else
        known->name = std::min(known->name, name);
}

void NativeKernelShards::addRefusal(const RefusedKernel& refusal)
{
    auto order = [](const RefusedKernel& kernel)
    { return std::tie(kernel.name, kernel.reason); };

    if (std::ranges::find(refusals, order(refusal), order) != refusals.end())
        return;

    refusals.add(refusal);
    std::ranges::sort(refusals, {}, order);
}

Vector<std::string> NativeKernelShards::sources(int shardCount) const
{
    auto ordered = kernels;
    std::ranges::sort(ordered,
                      {},
                      [](const ShardedKernel& kernel)
                      { return std::tie(kernel.name, kernel.text); });

    auto files = Vector<std::string> {};
    files.resize(shardCount, std::string {shardHeading});

    for (const auto& kernel: ordered)
        files[getShard(kernel.name, shardCount)] += "\n" + kernel.text;

    return files;
}

std::string NativeKernelShards::registrationSource() const
{
    auto identities = Vector<std::uint64_t> {};

    for (const auto& kernel: kernels)
        identities.add(kernel.identity);

    return emitNativeKernelRegistrations(identities, setName);
}

int runNativeKernelGenerator(int argc, const char* const* argv)
{
    auto directory = FilePath {};
    auto shardCount = 0;
    auto setName = std::string {};

    auto cli = Args::Parser {"CpuKernelGenerator",
                             "Generates C++ for an app's compute kernels."};
    cli.option("--out", directory, "the directory the files go in")
        .hint("<dir>")
        .required();
    cli.option("--shards", shardCount, "the number of C++ files")
        .hint("<count>")
        .required();
    cli.option("--set", setName, "a C++ name of the target's own for its kernels")
        .hint("<identifier>")
        .required();

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    if (shardCount < 1)
    {
        Console::printError("CPU kernels: --shards needs a positive number");
        return 1;
    }

    if (ShaderSets::registered().empty())
    {
        Console::printError(
            "CPU kernels: no EACP_SHADER_SET() in the SOURCES of "
            "eacp_add_precompiled_shaders (eacp/GPU/Codegen/ShaderSets.h)");
        return 1;
    }

    try
    {
        writeShards(directory, shardCount, setName);
        return 0;
    }
    catch (const std::exception& error)
    {
        Console::printError(Strings::format("CPU kernels: {}", error.what()));
        return 1;
    }
}
} // namespace eacp::GPU::CpuCompute
