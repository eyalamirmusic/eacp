#include "ShaderLibrary.h"

#include "../Device/Device.h"
#include "../Spirv/SpirvCompiler.h"
#include "../Vulkan/VulkanTypes.h"
#include "PrecompiledShaders.h"
#include "ShaderCompilation.h"
#include "ShaderSource.h"

#include <cstring>

// The entry names ShaderSource carries are ignored: the entry point is main.

namespace eacp::GPU
{
namespace
{
constexpr auto glslangCompilerName = std::string_view {"glslang"};

VkShaderModule makeShaderModule(VkDevice device, const Vector<std::uint32_t>& words)
{
    VkShaderModuleCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = words.getSize() * sizeof(std::uint32_t);
    info.pCode = words.data();

    auto module = VkShaderModule {VK_NULL_HANDLE};

    if (vkCreateShaderModule(device, &info, nullptr, &module) != VK_SUCCESS)
        return VK_NULL_HANDLE;

    return module;
}

// Copied rather than pointed at: an embedded array has no 4-byte alignment.
Vector<std::uint32_t> spirvWordsFrom(const ResEmbed::DataView& bytes)
{
    auto words = Vector<std::uint32_t>((int) (bytes.size() / sizeof(std::uint32_t)));
    std::memcpy(words.data(), bytes.data(), words.getSize() * sizeof(std::uint32_t));
    return words;
}

// The five-word header with SPIR-V's magic number first, in a whole number of
// words. vkCreateShaderModule is allowed to take anything else on trust.
bool isSpirvModule(const ResEmbed::DataView& bytes)
{
    constexpr auto magic = std::uint32_t {0x07230203};
    constexpr auto headerWords = std::size_t {5};

    if (bytes.size() % sizeof(std::uint32_t) != 0
        || bytes.size() < headerWords * sizeof(std::uint32_t))
        return false;

    auto first = std::uint32_t {};
    std::memcpy(&first, bytes.data(), sizeof(first));
    return first == magic;
}

ShaderStage shaderStageOf(Spirv::Stage stage)
{
    switch (stage)
    {
        case Spirv::Stage::Vertex:
            return ShaderStage::Vertex;
        case Spirv::Stage::Fragment:
            return ShaderStage::Fragment;
        case Spirv::Stage::Compute:
            break;
    }

    return ShaderStage::Compute;
}

struct PrecompiledSpirvStage
{
    Spirv::Stage stage;
    VkShaderModule* module;
    int textureBindingBase;
};

bool tracesRays(const ShaderSource& source)
{
    return source.usesRayQueries || Spirv::declaresRayQueries(source.source);
}

// The device's target, or for a source that traces the lowest at or above
// SPIR-V 1.4, which on a device with ray queries is the device's own.
Spirv::Target spirvTargetFor(const ShaderSource& source)
{
    const auto target = getVulkanShared().getSpirvTarget();
    return tracesRays(source) ? Spirv::targetForRayQueries(target) : target;
}

// The storage-buffer slots whose binding a module declares an acceleration
// structure at: a kernel's slots sit at vulkanComputeBufferBinding, a render
// stage's at vulkanBufferBinding.
std::uint32_t accelerationStructureSlotsOf(const Vector<std::uint32_t>& words,
                                           Spirv::Stage stage)
{
    const auto isCompute = stage == Spirv::Stage::Compute;
    const auto slotCount = isCompute ? maxComputeBufferSlots : maxBufferSlots;
    auto slots = std::uint32_t {0};

    for (auto binding: spirvAccelerationStructureBindings(words))
    {
        for (auto slot = 0; slot < slotCount; ++slot)
        {
            const auto slotBinding = isCompute ? vulkanComputeBufferBinding(slot)
                                               : vulkanBufferBinding(slot);

            if (slotBinding == binding)
                slots |= 1u << slot;
        }
    }

    return slots;
}
} // namespace

struct ShaderLibrary::Native
{
    Native(Device& device, const ShaderSource& source, CompilationInfo& messages)
    {
        if (!device.isValid())
        {
            messages.add(CompilationMessageType::Error,
                         "there is no Vulkan device to compile the library on");
            return;
        }

        // An empty source is a build something declined to make, and whatever
        // declined it has already said why - see ComputeProgram::prepare. There
        // is nothing here to compile and nothing for glslang to log.
        if (source.source.empty())
        {
            messages.add(CompilationMessageType::Error,
                         "the source is empty: what built it declined to");
            return;
        }

        // A module with a ray query is one this device cannot take at all.
        if (tracesRays(source) && !getVulkanShared().supportsRayQueries())
        {
            messages.add(CompilationMessageType::Error,
                         "the shader traces rays and " + device.name()
                             + " has no ray queries "
                               "(Device::supportsRayQueries() is false)");
            return;
        }

        context = &getVulkanContext(device);
        target = spirvTargetFor(source);

        if (loadPrecompiled(source))
            return;

        if (source.isCompute())
        {
            compileStage(Spirv::Stage::Compute,
                         source.source,
                         program.compute,
                         vulkanComputeTextureBinding(0),
                         messages);
            return;
        }

        // Two compiles of one source, guarded by EACP_VERTEX and EACP_FRAGMENT.
        compileStage(Spirv::Stage::Vertex,
                     source.source,
                     program.vertex,
                     vulkanTextureBinding(0),
                     messages);

        if (source.hasFragment())
            compileStage(Spirv::Stage::Fragment,
                         source.source,
                         program.fragment,
                         vulkanTextureBinding(0),
                         messages);
    }

    // Deferred, a pipeline holding no reference to the module it was built from.
    ~Native() { releaseModules(); }

    void releaseModules()
    {
        if (context == nullptr)
            return;

        for (auto module: {program.vertex, program.fragment, program.compute})
        {
            if (module == VK_NULL_HANDLE)
                continue;

            context->deferRelease(
                [device = context->getDevice(), module]
                { vkDestroyShaderModule(device, module, nullptr); });
        }

        program = {};
    }

    // At once rather than deferred: no pipeline has seen these yet, and the
    // retired list is the owning thread's, while a library may be built on a
    // worker (ShaderWarmUp).
    void destroyUnusedModules()
    {
        for (auto module: {program.vertex, program.fragment, program.compute})
            if (module != VK_NULL_HANDLE)
                vkDestroyShaderModule(context->getDevice(), module, nullptr);

        program = {};
    }

    Vector<PrecompiledSpirvStage> precompiledStages(const ShaderSource& source)
    {
        if (source.isCompute())
            return {{Spirv::Stage::Compute,
                     &program.compute,
                     vulkanComputeTextureBinding(0)}};

        auto stages = Vector<PrecompiledSpirvStage> {
            {Spirv::Stage::Vertex, &program.vertex, vulkanTextureBinding(0)}};

        if (source.hasFragment())
            stages.add({Spirv::Stage::Fragment,
                        &program.fragment,
                        vulkanTextureBinding(0)});

        return stages;
    }

    // Loads every stage's precompiled SPIR-V, for the target this device was
    // given, when all of them are there, and says whether they loaded; when
    // not, the source is compiled instead.
    bool loadPrecompiled(const ShaderSource& source)
    {
        const auto key = Precompiled::keyFor(source);
        const auto stages = precompiledStages(source);

        auto modules = Vector<Vector<std::uint32_t>> {};

        for (const auto& stage: stages)
        {
            const auto name =
                Precompiled::spirvResourceName(key, target, stage.stage);
            const auto bytes = Precompiled::find(name);

            if (!bytes)
            {
                Precompiled::reportMissIfDeclared(source, name);
                return false;
            }

            if (!isSpirvModule(bytes))
            {
                Precompiled::reportMiss(name, "it is not a SPIR-V module");
                return false;
            }

            modules.add(spirvWordsFrom(bytes));
        }

        for (auto index = 0; index < stages.size(); ++index)
        {
            const auto& stage = stages[index];

            if (installStage(modules[index],
                             stage.stage,
                             *stage.module,
                             stage.textureBindingBase))
                continue;

            destroyUnusedModules();

            Precompiled::reportMiss(
                Precompiled::spirvResourceName(key, target, stage.stage),
                "vkCreateShaderModule refused it");
            return false;
        }

        precompiled = true;
        return true;
    }

    void compileStage(Spirv::Stage stage,
                      const std::string& source,
                      VkShaderModule& module,
                      int textureBindingBase,
                      CompilationInfo& messages)
    {
        const auto result = Spirv::compileGlsl(stage, source, target);
        compiler = glslangCompilerName;

        const auto shaderStage = shaderStageOf(stage);
        messages.append(
            parseGlslangLog({result.log, shaderStage, !result.succeeded()}));

        if (!result.succeeded())
        {
            if (!messages.hasErrors())
                messages.add(CompilationMessageType::Error,
                             "glslang compiled no SPIR-V and said nothing",
                             shaderStage);
            return;
        }

        if (!installStage(result.words, stage, module, textureBindingBase))
            messages.add(CompilationMessageType::Error,
                         "vkCreateShaderModule refused the SPIR-V glslang compiled",
                         shaderStage);
    }

    bool installStage(const Vector<std::uint32_t>& words,
                      Spirv::Stage stage,
                      VkShaderModule& module,
                      int textureBindingBase)
    {
        module = makeShaderModule(context->getDevice(), words);

        if (module == VK_NULL_HANDLE)
            return false;

        // The module rather than the graph: the layout has to describe the
        // SPIR-V the driver is given.
        program.textures.merge(spirvTextureBindings(words, textureBindingBase));
        program.accelerationStructureSlots |=
            accelerationStructureSlotsOf(words, stage);
        getVulkanShared().fillPlaceholders(program.textures);
        return true;
    }

    VulkanContext* context = nullptr;
    Spirv::Target target = Spirv::Target::vulkan13Spirv16;
    VulkanShaderProgram program;
    bool precompiled = false;
    std::string_view compiler;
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

void* ShaderLibrary::nativeLibrary(const PipelineConstants&) const
{
    return nativeLibrary();
}

CompilationInfo ShaderLibrary::compilationInfo(const PipelineConstants&) const
{
    return compilation;
}

bool ShaderLibrary::isValid() const
{
    if (impl->program.compute != VK_NULL_HANDLE)
        return true;

    return impl->program.vertex != VK_NULL_HANDLE
           && (!hasFragment() || impl->program.fragment != VK_NULL_HANDLE);
}

bool ShaderLibrary::isPrecompiled() const
{
    return impl->precompiled;
}

bool ShaderLibrary::isPrecompiled(const PipelineConstants&) const
{
    return isPrecompiled();
}

void* ShaderLibrary::nativeLibrary() const
{
    return const_cast<VulkanShaderProgram*>(&impl->program);
}
} // namespace eacp::GPU
