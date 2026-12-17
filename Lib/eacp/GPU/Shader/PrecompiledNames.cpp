#include "PrecompiledNames.h"
#include "ShaderSource.h"

#include <eacp/Core/Utils/Hash.h>
#include <eacp/Core/Utils/Strings.h>

namespace eacp::GPU::Spirv
{
std::string_view targetName(Target target)
{
    switch (target)
    {
        case Target::vulkan11Spirv13:
            return "vk11spv13";
        case Target::vulkan11Spirv14:
            return "vk11spv14";
        case Target::vulkan13Spirv16:
            return "vk13spv16";
    }

    return {};
}
} // namespace eacp::GPU::Spirv

namespace eacp::GPU::Precompiled
{
std::string keyFor(std::string_view sourceText)
{
    return Strings::formatHex(Hashing::fnv1a64(sourceText));
}

std::string keyFor(const ShaderSource& source)
{
    return keyFor(std::string_view {source.source});
}

std::string variantKeyFor(std::string_view sourceKey,
                          const PipelineConstants& constants)
{
    if (constants.isEmpty())
        return std::string {sourceKey};

    auto text = std::string {sourceKey};

    for (const auto& define: hlslDefinesFor(constants))
        text += Strings::concat("\n#define ", define.name, " ", define.value);

    return keyFor(text);
}

std::string resourceName(std::string_view key, std::string_view suffix)
{
    auto name = std::string(key);
    name += suffix;
    return name;
}

std::string declarationName(std::string_view shaderName)
{
    return resourceName(keyFor(shaderName), declarationSuffix);
}

std::string_view spirvStageSuffix(Spirv::Stage stage)
{
    switch (stage)
    {
        case Spirv::Stage::Vertex:
            return ".vert.spv";
        case Spirv::Stage::Fragment:
            return ".frag.spv";
        case Spirv::Stage::Compute:
            return ".comp.spv";
    }

    return {};
}

std::string
    spirvResourceName(std::string_view key, Spirv::Target target, Spirv::Stage stage)
{
    auto name = resourceName(key, ".");
    name += Spirv::targetName(target);
    name += spirvStageSuffix(stage);
    return name;
}
} // namespace eacp::GPU::Precompiled
