#include "WebGPUContext.h"

#include "../Buffer/Buffer.h"
#include "../Codegen/ShaderBindings.h"
#include "../Device/Device.h"

#include <eacp/Core/Threads/EventLoop-Web.h>
#include <eacp/Core/Utils/Logging.h>

#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <memory>

// clang-format off
EM_JS(int, eacpWebGPUHasDevice, (), {
    return Module["preinitializedWebGPUDevice"] ? 1 : 0;
});

EM_JS_DEPS(eacpWebGPUAdapterNameDeps, "$stringToNewUTF8");

EM_JS(char*, eacpWebGPUAdapterName, (), {
    return stringToNewUTF8(Module["eacpWebGPUAdapterName"] || "WebGPU");
});

extern "C"
{
    EMSCRIPTEN_KEEPALIVE void eacpWebGPUScopeAnswered(void* state, const char* error);
}

// Pops the device's innermost error scope and hands its answer to
// eacpWebGPUScopeAnswered on a later turn - null for none. Not
// wgpu::Device::PopErrorScope, which holds a runtime keepalive until the scope
// answers: quit()'s emscripten_force_exit zeroes the count, so releasing it
// after an app quit with a scope open asserts and aborts the exit. An answer
// after the exit is dropped, as callUserCallback drops every callback then.
EM_JS_DEPS(eacpWebGPUScopes, "$callUserCallback,$stackSave,$stackRestore,$stringToUTF8OnStack");

EM_JS(void, eacpWebGPUPopScopeLater, (void* state), {
    var answer = function(message) {
        callUserCallback(function() {
            if (message === null) {
                _eacpWebGPUScopeAnswered(state, 0);
                return;
            }
            var sp = stackSave();
            _eacpWebGPUScopeAnswered(state, stringToUTF8OnStack(message));
            stackRestore(sp);
        });
    };
    Module["preinitializedWebGPUDevice"]["popErrorScope"]().then(
        function(error) { answer(error ? String(error["message"]) : null); },
        function(failure) { answer(String(failure)); });
});
// clang-format on

void eacpWebGPUScopeAnswered(void* state, const char* error)
{
    using eacp::GPU::WebGPURefusal;

    auto refusal = std::unique_ptr<std::shared_ptr<WebGPURefusal>> {
        static_cast<std::shared_ptr<WebGPURefusal>*>(state)};

    if (error == nullptr)
        return;

    (*refusal)->refused = true;
    eacp::LOG("WebGPU: ", (*refusal)->what, " was refused: ", error);
}

namespace eacp::GPU
{
namespace
{
constexpr std::uint64_t uniformChunkBytes = 256 * 1024;

// Chunks kept for reuse beyond what one recording needs are let go; a frame
// that needed more makes them again.
constexpr std::size_t maxPooledUniformChunks = 32;

// What a streaming buffer gathers before it is written without waiting for the
// submit, so that a frame streaming a great deal - a level load redrawing its
// loading screen inside one frame - holds a few megabytes and not all of it.
constexpr std::size_t stagedFlushBytes = 4 * 1024 * 1024;

// Bind groups kept at most before the cache starts over.
constexpr std::size_t maxCachedBindGroups = 4096;
constexpr std::uint64_t uniformBlockAlignment = 16;
constexpr std::uint64_t emptyBufferBytes = 256;

// WebGPUContext::writeWordBytes: edit.x is the word, edit.y the bytes to set
// and edit.z their values.
constexpr std::string_view wordBytesSource = R"(
@group(0) @binding(0) var<storage, read_write> words: array<u32>;
@group(0) @binding(1) var<uniform> edit: vec4<u32>;

@compute @workgroup_size(1)
fn main()
{
    words[edit.x] = (words[edit.x] & ~edit.y) | (edit.z & edit.y);
}
)";

std::string_view trimmed(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1);

    while (!text.empty()
           && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
        text.remove_suffix(1);

    return text;
}

int parseNumberAfter(std::string_view text, std::string_view marker)
{
    auto at = text.find(marker);

    if (at == std::string_view::npos)
        return -1;

    auto digits = text.substr(at + marker.size());
    auto value = -1;
    std::from_chars(digits.data(), digits.data() + digits.size(), value);
    return value;
}

wgpu::TextureViewDimension dimensionNamed(std::string_view name)
{
    if (name == "1d")
        return wgpu::TextureViewDimension::e1D;

    if (name == "2d_array")
        return wgpu::TextureViewDimension::e2DArray;

    if (name == "cube")
        return wgpu::TextureViewDimension::Cube;

    if (name == "cube_array")
        return wgpu::TextureViewDimension::CubeArray;

    if (name == "3d")
        return wgpu::TextureViewDimension::e3D;

    return wgpu::TextureViewDimension::e2D;
}

wgpu::TextureSampleType sampleTypeNamed(std::string_view name)
{
    if (name == "u32")
        return wgpu::TextureSampleType::Uint;

    if (name == "i32")
        return wgpu::TextureSampleType::Sint;

    return wgpu::TextureSampleType::Float;
}

struct StorageFormatName
{
    std::string_view name;
    wgpu::TextureFormat format;
};

constexpr StorageFormatName storageFormatNames[] = {
    {"rgba8unorm", wgpu::TextureFormat::RGBA8Unorm},
    {"rgba8snorm", wgpu::TextureFormat::RGBA8Snorm},
    {"rgba8uint", wgpu::TextureFormat::RGBA8Uint},
    {"rgba8sint", wgpu::TextureFormat::RGBA8Sint},
    {"rgba16uint", wgpu::TextureFormat::RGBA16Uint},
    {"rgba16sint", wgpu::TextureFormat::RGBA16Sint},
    {"rgba16float", wgpu::TextureFormat::RGBA16Float},
    {"rgba16unorm", wgpu::TextureFormat::RGBA16Unorm},
    {"r32uint", wgpu::TextureFormat::R32Uint},
    {"r32sint", wgpu::TextureFormat::R32Sint},
    {"r32float", wgpu::TextureFormat::R32Float},
    {"rg32uint", wgpu::TextureFormat::RG32Uint},
    {"rg32sint", wgpu::TextureFormat::RG32Sint},
    {"rg32float", wgpu::TextureFormat::RG32Float},
    {"rgba32uint", wgpu::TextureFormat::RGBA32Uint},
    {"rgba32sint", wgpu::TextureFormat::RGBA32Sint},
    {"rgba32float", wgpu::TextureFormat::RGBA32Float},
    {"bgra8unorm", wgpu::TextureFormat::BGRA8Unorm},
    {"r8unorm", wgpu::TextureFormat::R8Unorm},
    {"r8uint", wgpu::TextureFormat::R8Uint},
    {"r8sint", wgpu::TextureFormat::R8Sint},
    {"rg8unorm", wgpu::TextureFormat::RG8Unorm},
    {"rg8uint", wgpu::TextureFormat::RG8Uint},
    {"rg8sint", wgpu::TextureFormat::RG8Sint},
    {"r16float", wgpu::TextureFormat::R16Float},
    {"r16uint", wgpu::TextureFormat::R16Uint},
    {"r16sint", wgpu::TextureFormat::R16Sint},
    {"r16unorm", wgpu::TextureFormat::R16Unorm},
    {"rg16float", wgpu::TextureFormat::RG16Float},
    {"rg16uint", wgpu::TextureFormat::RG16Uint},
    {"rg16sint", wgpu::TextureFormat::RG16Sint},
    {"rg16unorm", wgpu::TextureFormat::RG16Unorm},
    {"rgb10a2unorm", wgpu::TextureFormat::RGB10A2Unorm},
    {"rgb10a2uint", wgpu::TextureFormat::RGB10A2Uint},
    {"rg11b10ufloat", wgpu::TextureFormat::RG11B10Ufloat},
};

wgpu::TextureFormat storageFormatNamed(std::string_view name)
{
    for (const auto& entry: storageFormatNames)
        if (entry.name == name)
            return entry.format;

    return wgpu::TextureFormat::Undefined;
}

wgpu::StorageTextureAccess storageAccessNamed(std::string_view name)
{
    if (name == "read")
        return wgpu::StorageTextureAccess::ReadOnly;

    if (name == "read_write")
        return wgpu::StorageTextureAccess::ReadWrite;

    return wgpu::StorageTextureAccess::WriteOnly;
}

// The text between the first '<' and its '>', split at the first comma.
std::pair<std::string_view, std::string_view>
    templateArguments(std::string_view type)
{
    auto open = type.find('<');
    auto close = type.rfind('>');

    if (open == std::string_view::npos || close == std::string_view::npos
        || close < open)
        return {};

    auto inside = type.substr(open + 1, close - open - 1);
    auto comma = inside.find(',');

    if (comma == std::string_view::npos)
        return {trimmed(inside), {}};

    return {trimmed(inside.substr(0, comma)), trimmed(inside.substr(comma + 1))};
}

void classifyTexture(std::string_view type, WebGPUBinding& binding)
{
    constexpr auto storagePrefix = std::string_view {"texture_storage_"};
    constexpr auto depthPrefix = std::string_view {"texture_depth_"};
    constexpr auto multisampledPrefix = std::string_view {"texture_multisampled_"};

    auto shape = type.substr(0, type.find('<'));
    auto [first, second] = templateArguments(type);

    if (shape.starts_with(storagePrefix))
    {
        binding.kind = WebGPUBindingKind::StorageTexture;
        binding.dimension = dimensionNamed(shape.substr(storagePrefix.size()));
        binding.storageFormat = storageFormatNamed(first);
        binding.storageAccess = storageAccessNamed(second);
        return;
    }

    binding.kind = WebGPUBindingKind::Texture;

    if (shape.starts_with(depthPrefix))
    {
        auto rest = shape.substr(depthPrefix.size());
        binding.sampleType = wgpu::TextureSampleType::Depth;
        binding.multisampled = rest.starts_with("multisampled");
        binding.dimension = binding.multisampled ? wgpu::TextureViewDimension::e2D
                                                 : dimensionNamed(rest);
        return;
    }

    if (shape.starts_with(multisampledPrefix))
    {
        binding.multisampled = true;
        binding.dimension = wgpu::TextureViewDimension::e2D;
        binding.sampleType = sampleTypeNamed(first) == wgpu::TextureSampleType::Float
                                 ? wgpu::TextureSampleType::UnfilterableFloat
                                 : sampleTypeNamed(first);
        return;
    }

    binding.dimension =
        dimensionNamed(shape.substr(std::string_view {"texture_"}.size()));
    binding.sampleType = sampleTypeNamed(first);
}

std::optional<WebGPUBinding> parseBindingLine(std::string_view line)
{
    if (line.find("@group(0)") == std::string_view::npos)
        return std::nullopt;

    auto binding = WebGPUBinding {};
    binding.binding = parseNumberAfter(line, "@binding(");

    auto var = line.find("var");

    if (binding.binding < 0 || var == std::string_view::npos)
        return std::nullopt;

    auto declaration = line.substr(var + 3);
    auto addressSpace = std::string_view {};

    if (declaration.starts_with("<"))
    {
        auto close = declaration.find('>');

        if (close == std::string_view::npos)
            return std::nullopt;

        addressSpace = trimmed(declaration.substr(1, close - 1));
        declaration = declaration.substr(close + 1);
    }

    auto colon = declaration.find(':');
    auto end = declaration.rfind(';');

    if (colon == std::string_view::npos)
        return std::nullopt;

    binding.name = std::string(trimmed(declaration.substr(0, colon)));

    auto type = trimmed(declaration.substr(
        colon + 1, end == std::string_view::npos ? end : end - colon - 1));

    if (addressSpace == "uniform")
    {
        binding.kind = WebGPUBindingKind::UniformBuffer;
        return binding;
    }

    if (addressSpace.starts_with("storage"))
    {
        binding.kind = addressSpace.find("read_write") != std::string_view::npos
                           ? WebGPUBindingKind::StorageBuffer
                           : WebGPUBindingKind::ReadOnlyStorageBuffer;
        return binding;
    }

    if (type.starts_with("sampler_comparison"))
    {
        binding.kind = WebGPUBindingKind::Sampler;
        binding.samplerType = wgpu::SamplerBindingType::Comparison;
        return binding;
    }

    if (type.starts_with("sampler"))
    {
        binding.kind = WebGPUBindingKind::Sampler;
        return binding;
    }

    if (type.starts_with("texture_"))
    {
        classifyTexture(type, binding);
        return binding;
    }

    return std::nullopt;
}

const WebGPUBinding* findBinding(const Vector<WebGPUBinding>& bindings, int number)
{
    for (const auto& binding: bindings)
        if (binding.binding == number)
            return &binding;

    return nullptr;
}

// A filtering sampler beside a texture WebGPU will not filter fails the
// pipeline, so the sampler of such a slot is declared non-filtering.
bool isUnfilterable(const WebGPUBinding& binding)
{
    return binding.kind == WebGPUBindingKind::Texture
           && binding.sampleType != wgpu::TextureSampleType::Float;
}

bool isIdentifierCharacter(char c)
{
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

// Whether `text` occurs in the source not followed by more of an identifier,
// so sampler1 does not match inside sampler12.
bool containsWhole(std::string_view source, std::string_view text)
{
    for (auto at = source.find(text); at != std::string_view::npos;
         at = source.find(text, at + 1))
    {
        const auto end = at + text.size();

        if (end == source.size() || !isIdentifierCharacter(source[end]))
            return true;
    }

    return false;
}

// Whether the source samples `texture` through `sampler` anywhere: a texture
// builtin takes the two as its first arguments, side by side.
bool isSampledThrough(std::string_view source,
                      const WebGPUBinding& texture,
                      const WebGPUBinding& sampler)
{
    return containsWhole(source, texture.name + ", " + sampler.name);
}

// A sampler-only slot is declared as a plain sampler, but one a comparison
// samples through has to be bound as a comparison sampler.
bool isComparedThrough(std::string_view source,
                       const WebGPUBinding& texture,
                       const WebGPUBinding& sampler)
{
    const auto pair = texture.name + ", " + sampler.name;

    for (auto call: {"textureSampleCompare(",
                     "textureSampleCompareLevel(",
                     "textureGatherCompare("})
        if (containsWhole(source, call + pair))
            return true;

    return false;
}

void pairSamplersWithTextures(Vector<WebGPUBinding>& bindings,
                              std::string_view source)
{
    for (auto& binding: bindings)
    {
        if (binding.kind != WebGPUBindingKind::Sampler
            || binding.samplerType != wgpu::SamplerBindingType::Filtering)
            continue;

        const auto slot = binding.binding - webgpuSamplerBinding(0);
        const auto* sameSlot = findBinding(bindings, webgpuTextureBinding(slot));

        if (sameSlot != nullptr && isUnfilterable(*sameSlot))
            binding.samplerType = wgpu::SamplerBindingType::NonFiltering;

        for (const auto& texture: bindings)
            if (isUnfilterable(texture)
                && isSampledThrough(source, texture, binding))
                binding.samplerType = wgpu::SamplerBindingType::NonFiltering;

        for (const auto& texture: bindings)
            if (isComparedThrough(source, texture, binding))
                binding.samplerType = wgpu::SamplerBindingType::Comparison;
    }
}

wgpu::AddressMode toWGPUAddressMode(SamplerAddressMode mode)
{
    switch (mode)
    {
        case SamplerAddressMode::Repeat:
            return wgpu::AddressMode::Repeat;
        case SamplerAddressMode::MirrorRepeat:
            return wgpu::AddressMode::MirrorRepeat;
        default:
            return wgpu::AddressMode::ClampToEdge;
    }
}

wgpu::FilterMode toWGPUFilter(SamplerFilter filter)
{
    return filter == SamplerFilter::Linear ? wgpu::FilterMode::Linear
                                           : wgpu::FilterMode::Nearest;
}

wgpu::ShaderStage visibilityOf(const WebGPUBinding& binding, bool compute)
{
    if (compute)
        return wgpu::ShaderStage::Compute;

    auto writable =
        binding.kind == WebGPUBindingKind::StorageBuffer
        || (binding.kind == WebGPUBindingKind::StorageTexture
            && binding.storageAccess != wgpu::StorageTextureAccess::ReadOnly);

    if (writable)
        return wgpu::ShaderStage::Fragment;

    return wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
}

wgpu::BindGroupLayoutEntry layoutEntryFor(const WebGPUBinding& binding, bool compute)
{
    auto entry = wgpu::BindGroupLayoutEntry {};
    entry.binding = static_cast<std::uint32_t>(binding.binding);
    entry.visibility = visibilityOf(binding, compute);

    switch (binding.kind)
    {
        case WebGPUBindingKind::UniformBuffer:
            entry.buffer.type = wgpu::BufferBindingType::Uniform;
            break;
        case WebGPUBindingKind::ReadOnlyStorageBuffer:
            entry.buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
            break;
        case WebGPUBindingKind::StorageBuffer:
            entry.buffer.type = wgpu::BufferBindingType::Storage;
            break;
        case WebGPUBindingKind::Texture:
            entry.texture.sampleType = binding.sampleType;
            entry.texture.viewDimension = binding.dimension;
            entry.texture.multisampled = binding.multisampled;
            break;
        case WebGPUBindingKind::StorageTexture:
            entry.storageTexture.access = binding.storageAccess;
            entry.storageTexture.format = binding.storageFormat;
            entry.storageTexture.viewDimension = binding.dimension;
            break;
        case WebGPUBindingKind::Sampler:
            entry.sampler.type = binding.samplerType;
            break;
    }

    return entry;
}

int layersOf(wgpu::TextureViewDimension dimension)
{
    if (dimension == wgpu::TextureViewDimension::Cube
        || dimension == wgpu::TextureViewDimension::CubeArray)
        return 6;

    return 1;
}

std::string emptyViewKey(const WebGPUBinding& binding)
{
    return std::to_string(static_cast<int>(binding.kind)) + ":"
           + std::to_string(static_cast<int>(binding.sampleType)) + ":"
           + std::to_string(static_cast<int>(binding.dimension)) + ":"
           + std::to_string(binding.multisampled ? 1 : 0) + ":"
           + std::to_string(static_cast<int>(binding.storageFormat));
}

wgpu::TextureFormat emptyTextureFormat(const WebGPUBinding& binding)
{
    if (binding.kind == WebGPUBindingKind::StorageTexture)
        return binding.storageFormat;

    switch (binding.sampleType)
    {
        case wgpu::TextureSampleType::Depth:
            return wgpu::TextureFormat::Depth32Float;
        case wgpu::TextureSampleType::Uint:
            return wgpu::TextureFormat::RGBA8Uint;
        case wgpu::TextureSampleType::Sint:
            return wgpu::TextureFormat::RGBA8Sint;
        default:
            return wgpu::TextureFormat::RGBA8Unorm;
    }
}

double constantValueOf(const PipelineConstant& constant)
{
    switch (constant.type)
    {
        case PipelineConstantType::Bool:
            return constant.asBool() ? 1.0 : 0.0;
        case PipelineConstantType::Int:
            return static_cast<double>(constant.asInt());
        case PipelineConstantType::UInt:
            return static_cast<double>(constant.asUInt());
        default:
            return static_cast<double>(constant.asFloat());
    }
}
} // namespace

WebGPUConstantEntries::WebGPUConstantEntries(const PipelineConstants& constants)
{
    for (const auto& constant: constants.values)
        keys.add(std::to_string(constant.id));

    auto index = 0;

    for (const auto& constant: constants.values)
    {
        const auto& key = keys[index++];
        auto& entry = entries.create();
        entry.key = wgpu::StringView {key.data(), key.size()};
        entry.value = constantValueOf(constant);
    }
}

Vector<WebGPUBinding> scanWgslBindings(std::string_view source)
{
    const auto original = source;
    auto bindings = Vector<WebGPUBinding> {};

    while (!source.empty())
    {
        auto end = source.find('\n');
        auto line = source.substr(0, end);

        if (line.find("@binding(") != std::string_view::npos)
            if (auto binding = parseBindingLine(line))
                if (findBinding(bindings, binding->binding) == nullptr)
                    bindings.add(*binding);

        if (end == std::string_view::npos)
            break;

        source.remove_prefix(end + 1);
    }

    pairSamplersWithTextures(bindings, original);

    std::sort(bindings.begin(),
              bindings.end(),
              [](const WebGPUBinding& a, const WebGPUBinding& b)
              { return a.binding < b.binding; });

    return bindings;
}

Vector<WebGPUBinding> withUnfilterableTextures(Vector<WebGPUBinding> bindings,
                                               const Vector<int>& unfilterable,
                                               std::string_view source)
{
    for (auto& binding: bindings)
        if (binding.kind == WebGPUBindingKind::Texture
            && binding.sampleType == wgpu::TextureSampleType::Float
            && std::find(unfilterable.begin(), unfilterable.end(), binding.binding)
                   != unfilterable.end())
            binding.sampleType = wgpu::TextureSampleType::UnfilterableFloat;

    pairSamplersWithTextures(bindings, source);
    return bindings;
}

// Marks the table dirty only for a binding seen for the first time; the setters
// below mark it for a change of what is bound, and binding the same resource
// again leaves the group as it is.
WebGPUBindingTable::Resource& WebGPUBindingTable::resourceAt(int binding)
{
    for (auto& resource: resources)
        if (resource.binding == binding)
            return resource;

    dirty = true;
    auto& added = resources.create();
    added.binding = binding;
    return added;
}

const WebGPUBindingTable::Resource*
    WebGPUBindingTable::findResource(int binding) const
{
    for (const auto& resource: resources)
        if (resource.binding == binding)
            return &resource;

    return nullptr;
}

void WebGPUBindingTable::bindBuffer(int binding,
                                    const wgpu::Buffer& buffer,
                                    std::uint64_t offset,
                                    std::uint64_t size)
{
    auto& resource = resourceAt(binding);

    if (resource.buffer.Get() != buffer.Get() || resource.offset != offset
        || resource.size != size)
        dirty = true;

    resource.buffer = buffer;
    resource.offset = offset;
    resource.size = size;
}

void WebGPUBindingTable::bindDynamicBuffer(int binding,
                                           const wgpu::Buffer& buffer,
                                           std::uint64_t offset,
                                           std::uint64_t size)
{
    auto& resource = resourceAt(binding);

    if (resource.buffer.Get() != buffer.Get() || resource.size != size)
        dirty = true;

    resource.buffer = buffer;
    resource.offset = offset;
    resource.size = size;
}

std::uint32_t WebGPUBindingTable::offsetOf(int binding) const
{
    const auto* bound = findResource(binding);
    return bound != nullptr && bound->buffer != nullptr
               ? static_cast<std::uint32_t>(bound->offset)
               : 0u;
}

void WebGPUBindingTable::bindView(int binding,
                                  const wgpu::TextureView& view,
                                  bool filterable)
{
    auto& resource = resourceAt(binding);

    if (resource.view.Get() != view.Get() || resource.filterable != filterable)
        dirty = true;

    resource.view = view;
    resource.filterable = filterable;
}

Vector<int> WebGPUBindingTable::unfilterableBindings(
    const Vector<WebGPUBinding>& declared) const
{
    auto found = Vector<int> {};

    for (const auto& binding: declared)
    {
        if (binding.kind != WebGPUBindingKind::Texture
            || binding.sampleType != wgpu::TextureSampleType::Float)
            continue;

        const auto* bound = findResource(binding.binding);

        if (bound != nullptr && bound->view != nullptr && !bound->filterable)
            found.add(binding.binding);
    }

    return found;
}

bool WebGPUBindingTable::bindsWritable(const WebGPUBindingLayout& layout,
                                       const wgpu::Buffer& buffer) const
{
    for (const auto& binding: layout.bindings)
    {
        if (binding.kind != WebGPUBindingKind::StorageBuffer)
            continue;

        const auto* bound = findResource(binding.binding);

        if (bound != nullptr && bound->buffer.Get() == buffer.Get())
            return true;
    }

    return false;
}

void WebGPUBindingTable::bindSampler(int binding,
                                     const wgpu::Sampler& sampler,
                                     bool filtering)
{
    auto& resource = resourceAt(binding);

    if (resource.sampler.Get() != sampler.Get() || resource.filtering != filtering)
        dirty = true;

    resource.sampler = sampler;
    resource.filtering = filtering;
}

wgpu::BindGroup WebGPUBindingTable::makeGroup(WebGPUContext& context,
                                              const WebGPUBindingLayout& layout)
{
    dirty = false;

    if (layout.group == nullptr)
        return {};

    auto entries = Vector<wgpu::BindGroupEntry> {};

    for (const auto& binding: layout.bindings)
    {
        auto& entry = entries.create();
        entry.binding = static_cast<std::uint32_t>(binding.binding);
        const auto* bound = findResource(binding.binding);

        switch (binding.kind)
        {
            case WebGPUBindingKind::UniformBuffer:
            case WebGPUBindingKind::ReadOnlyStorageBuffer:
            case WebGPUBindingKind::StorageBuffer:
                if (bound != nullptr && bound->buffer != nullptr)
                {
                    // A dynamic binding is bound at 0; the draw adds its offset.
                    entry.buffer = bound->buffer;
                    entry.offset =
                        binding.binding == layout.dynamicBinding ? 0 : bound->offset;
                    entry.size = bound->size;
                }
                else
                {
                    entry.buffer = context.getEmptyBuffer(
                        binding.kind == WebGPUBindingKind::StorageBuffer);
                    entry.size = emptyBufferBytes;
                }
                break;
            case WebGPUBindingKind::Texture:
            case WebGPUBindingKind::StorageTexture:
                entry.textureView = bound != nullptr && bound->view != nullptr
                                        ? bound->view
                                        : context.getEmptyTextureView(binding);
                break;
            case WebGPUBindingKind::Sampler:
            {
                const auto usable =
                    bound != nullptr && bound->sampler != nullptr
                    && (binding.samplerType != wgpu::SamplerBindingType::NonFiltering
                        || !bound->filtering);

                entry.sampler = usable
                                    ? bound->sampler
                                    : context.getEmptySampler(binding.samplerType);
                break;
            }
        }
    }

    auto descriptor = wgpu::BindGroupDescriptor {};
    descriptor.layout = layout.group;
    descriptor.entryCount = entries.getSize();
    descriptor.entries = entries.data();
    return context.bindGroupFor(descriptor);
}

std::string withStorageFormats(std::string source,
                               const Vector<WebGPUStorageFormat>& formats)
{
    constexpr auto storagePrefix = std::string_view {"texture_storage_"};

    for (const auto& wanted: formats)
    {
        auto name = std::string_view {};

        for (const auto& entry: storageFormatNames)
            if (entry.format == wanted.format)
                name = entry.name;

        const auto marker = "@binding(" + std::to_string(wanted.binding) + ")";
        const auto line = source.find(marker);

        if (name.empty() || line == std::string::npos)
            continue;

        const auto type = source.find(storagePrefix, line);
        const auto lineEnd = source.find('\n', line);

        if (type == std::string::npos
            || (lineEnd != std::string::npos && type > lineEnd))
            continue;

        const auto open = source.find('<', type);
        const auto comma = source.find(',', open);

        if (open == std::string::npos || comma == std::string::npos)
            continue;

        source.replace(open + 1, comma - open - 1, name);
    }

    return source;
}

wgpu::ShaderModule makeWgslModule(const wgpu::Device& device,
                                  std::string_view source)
{
    auto wgsl = wgpu::ShaderSourceWGSL {};
    wgsl.code = wgpu::StringView {source.data(), source.size()};

    auto descriptor = wgpu::ShaderModuleDescriptor {};
    descriptor.nextInChain = &wgsl;
    return device.CreateShaderModule(&descriptor);
}

bool webgpuCanWait()
{
    return eacpWebCanSuspend() && !webgpuCanvasFrameIsOpen();
}

bool webgpuWaitUntil(const bool& done)
{
    if (done)
        return true;

    if (!webgpuCanWait())
        return false;

    while (!done)
        eacpWebSuspendUntilWoken(-1.0);

    return true;
}

void webgpuWake(bool& done)
{
    done = true;
    eacpWebWakeSuspended();
}

void webgpuLogReadbackRefused()
{
    LOG_ONCE("WebGPU: reading back from the GPU waits for it, which needs "
             "eacp-core-nested-pump (eacp_web_executable(<app> NESTED_PUMP)); "
             "Device::supportsReadback() is false, reads leave their destination "
             "as it was and a snapshot is empty");
}

std::uint64_t alignTo(std::uint64_t value, std::uint64_t alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

std::size_t toHostSize(std::uint64_t bytes)
{
    return static_cast<std::size_t>(bytes);
}

wgpu::RenderPipeline
    WebGPURenderPipeline::pipelineFor(wgpu::TextureFormat depthFormat,
                                      const Vector<int>& unfilterable,
                                      wgpu::IndexFormat stripIndexFormat)
{
    const auto indexFormat = stripIndexFormatFor(stripIndexFormat);

    for (const auto& variant: variants)
        if (variant.depthFormat == depthFormat
            && variant.unfilterable == unfilterable
            && variant.stripIndexFormat == indexFormat)
            return variant.pipeline;

    auto pipeline = build(depthFormat, indexFormat, layoutFor(unfilterable));
    variants.create(Variant {depthFormat, unfilterable, indexFormat, pipeline});
    return pipeline;
}

wgpu::IndexFormat
    WebGPURenderPipeline::stripIndexFormatFor(wgpu::IndexFormat format) const
{
    return isStrip ? format : wgpu::IndexFormat::Undefined;
}

const WebGPUBindingLayout&
    WebGPURenderPipeline::layoutFor(const Vector<int>& unfilterable)
{
    if (unfilterable.empty())
        return layout;

    for (const auto& variant: layouts)
        if (variant.unfilterable == unfilterable)
            return *variant.layout;

    auto& added = layouts.create(LayoutVariant {unfilterable, {}});
    added.layout.create(makeLayout(unfilterable));
    return *added.layout;
}

WebGPUContext::WebGPUContext()
{
    if (eacpWebGPUHasDevice() == 0)
        return;

    device = wgpu::Device::Acquire(emscripten_webgpu_get_device());

    if (device == nullptr)
        return;

    queue = device.GetQueue();
    device.GetLimits(&limits);

    auto* name = eacpWebGPUAdapterName();
    adapterName = name != nullptr ? name : "WebGPU";
    std::free(name);
}

bool WebGPUContext::isValid() const
{
    return device != nullptr;
}

bool WebGPUContext::hasFeature(wgpu::FeatureName feature) const
{
    return device != nullptr && device.HasFeature(feature);
}

bool WebGPUContext::isFilterable(wgpu::TextureFormat format) const
{
    switch (format)
    {
        case wgpu::TextureFormat::R16Unorm:
        case wgpu::TextureFormat::RG16Unorm:
        case wgpu::TextureFormat::RGBA16Unorm:
        case wgpu::TextureFormat::R16Snorm:
        case wgpu::TextureFormat::RG16Snorm:
        case wgpu::TextureFormat::RGBA16Snorm:
            return false;
        case wgpu::TextureFormat::R32Float:
        case wgpu::TextureFormat::RG32Float:
        case wgpu::TextureFormat::RGBA32Float:
            return hasFeature(wgpu::FeatureName::Float32Filterable);
        default:
            return true;
    }
}

const wgpu::Buffer& WebGPUContext::getIndirectScratch()
{
    if (indirectScratch == nullptr && isValid())
    {
        auto descriptor = wgpu::BufferDescriptor {};
        descriptor.size = alignTo(sizeof(std::uint32_t) * 3, 4);
        descriptor.usage = wgpu::BufferUsage::Indirect | wgpu::BufferUsage::CopyDst;
        indirectScratch = device.CreateBuffer(&descriptor);
    }

    return indirectScratch;
}

bool WebGPUContext::isStorageOffset(std::uint64_t offset) const
{
    const auto grid =
        std::max<std::uint64_t>(limits.minStorageBufferOffsetAlignment, 4);
    return offset % grid == 0;
}

OwningPointer<WebGPURecording> WebGPUContext::beginRecording()
{
    if (!isValid())
        return {};

    auto recording = makeOwned<WebGPURecording>();
    recording->encoder = device.CreateCommandEncoder();
    return recording;
}

void WebGPUContext::submit(WebGPURecording& recording)
{
    if (recording.encoder == nullptr)
        return;

    // What the commands read goes to the queue ahead of them: the streaming
    // buffers' gathered writes, and each uniform chunk's blocks in one write.
    flushStagedWrites();

    for (auto& chunk: recording.uniformChunks)
        if (chunk->used > 0)
            queue.WriteBuffer(
                chunk->buffer, 0, chunk->bytes.data(), toHostSize(alignTo(chunk->used, 4)));

    auto commands = recording.encoder.Finish();
    queue.Submit(1, &commands);

    recording.encoder = nullptr;

    for (auto& chunk: recording.uniformChunks)
    {
        chunk->used = 0;

        if (chunk->bytes.size() == uniformChunkBytes
            && uniformPool.size() < maxPooledUniformChunks)
            uniformPool.push_back(std::move(chunk));
    }

    recording.uniformChunks.clear();
}

WebGPUUniformSlice WebGPUContext::uploadUniforms(WebGPURecording& recording,
                                                 const void* data,
                                                 std::size_t bytes)
{
    if (!isValid() || data == nullptr || bytes == 0)
        return {};

    const auto size = alignTo(bytes, uniformBlockAlignment);
    const auto alignment =
        std::max<std::uint64_t>(limits.minUniformBufferOffsetAlignment, 16);

    auto* chunk = recording.uniformChunks.empty()
                      ? nullptr
                      : recording.uniformChunks.back().get();
    auto offset = chunk != nullptr ? alignTo(chunk->used, alignment) : 0;

    if (chunk == nullptr || offset + size > chunk->bytes.size())
    {
        if (size <= uniformChunkBytes && !uniformPool.empty())
        {
            recording.uniformChunks.push_back(std::move(uniformPool.back()));
            uniformPool.pop_back();
        }
        else
        {
            auto made = std::make_unique<WebGPUUniformChunk>();
            auto descriptor = wgpu::BufferDescriptor {};
            descriptor.size = std::max(uniformChunkBytes, size);
            descriptor.usage =
                wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;

            made->buffer = device.CreateBuffer(&descriptor);
            made->bytes.resize(toHostSize(descriptor.size));
            recording.uniformChunks.push_back(std::move(made));
        }

        chunk = recording.uniformChunks.back().get();
        offset = 0;
    }

    auto* destination = chunk->bytes.data() + toHostSize(offset);
    std::memcpy(destination, data, bytes);
    std::memset(destination + bytes, 0, toHostSize(size - bytes));
    chunk->used = offset + size;

    return WebGPUUniformSlice {chunk->buffer, offset, size};
}

wgpu::BindGroup WebGPUContext::bindGroupFor(const wgpu::BindGroupDescriptor& descriptor)
{
    auto hash = std::hash<const void*> {}(descriptor.layout.Get());
    const auto mix = [&hash](std::uint64_t value)
    { hash ^= std::hash<std::uint64_t> {}(value) + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2); };

    for (std::size_t i = 0; i < descriptor.entryCount; ++i)
    {
        const auto& entry = descriptor.entries[i];
        mix(entry.binding);
        mix(reinterpret_cast<std::uintptr_t>(entry.buffer.Get()));
        mix(entry.offset);
        mix(entry.size);
        mix(reinterpret_cast<std::uintptr_t>(entry.textureView.Get()));
        mix(reinterpret_cast<std::uintptr_t>(entry.sampler.Get()));
    }

    const auto matches = [&descriptor](const CachedBindGroup& cached)
    {
        if (cached.layout.Get() != descriptor.layout.Get()
            || cached.entries.size() != descriptor.entryCount)
            return false;

        for (std::size_t i = 0; i < descriptor.entryCount; ++i)
        {
            const auto& a = cached.entries[i];
            const auto& b = descriptor.entries[i];

            if (a.binding != b.binding || a.buffer.Get() != b.buffer.Get()
                || a.offset != b.offset || a.size != b.size
                || a.textureView.Get() != b.textureView.Get()
                || a.sampler.Get() != b.sampler.Get())
                return false;
        }

        return true;
    };

    auto& bucket = bindGroups[hash];

    for (const auto& cached: bucket)
        if (matches(cached))
            return cached.group;

    auto group = device.CreateBindGroup(&descriptor);

    if (group == nullptr)
        return group;

    // Cleared whole rather than aged: a frame's groups are made again in one
    // go, and a bound limit is all that matters (a key keeps its resources).
    if (cachedBindGroupCount >= maxCachedBindGroups)
    {
        bindGroups.clear();
        cachedBindGroupCount = 0;
    }

    auto cached = CachedBindGroup {};
    cached.layout = descriptor.layout;
    cached.entries.assign(descriptor.entries,
                          descriptor.entries + descriptor.entryCount);
    cached.group = group;
    bindGroups[hash].push_back(std::move(cached));
    ++cachedBindGroupCount;

    return group;
}

void WebGPUContext::stageWrite(WebGPUStagedBuffer& staged,
                               const void* data,
                               std::uint64_t bytes,
                               std::uint64_t offset)
{
    if (staged.buffer == nullptr || data == nullptr || bytes == 0
        || offset >= staged.size)
        return;

    const auto count = std::min<std::uint64_t>(bytes, staged.size - offset);
    const auto at = staged.bytes.size();
    const auto* source = static_cast<const std::uint8_t*>(data);
    staged.bytes.insert(staged.bytes.end(), source, source + toHostSize(count));

    if (!staged.runs.empty()
        && staged.runs.back().offset + staged.runs.back().size == offset)
        staged.runs.back().size += count;
    else
        staged.runs.push_back({offset, count, at});

    if (!staged.queued)
    {
        staged.queued = true;
        stagedBuffers.push_back(&staged);
    }

    // Written early rather than held: bytes a recorded draw reads are written
    // once a frame, so landing ahead of the submit is all that matters.
    if (staged.bytes.size() >= stagedFlushBytes)
        flushStaged(staged);
}

// Each run's whole words go to writeBuffer; a word a run only partly covers -
// at most one at each end, and none for a StreamingBuffers arena, whose
// slices are padded to whole alignment units - is edited on the GPU, keeping
// the bytes beside the run without knowing them.
void WebGPUContext::flushStaged(WebGPUStagedBuffer& staged)
{
    if (!staged.queued)
        return;

    staged.queued = false;
    stagedBuffers.erase(
        std::remove(stagedBuffers.begin(), stagedBuffers.end(), &staged),
        stagedBuffers.end());

    const auto partOfWord = [this, &staged](std::uint64_t word,
                                            std::uint64_t from,
                                            std::uint64_t to,
                                            const std::uint8_t* run,
                                            std::uint64_t runStart)
    {
        auto mask = std::uint32_t {0};
        auto bits = std::uint32_t {0};

        for (auto at = from; at < to; ++at)
        {
            const auto shift = static_cast<std::uint32_t>((at - word) * 8);
            mask |= 0xFFu << shift;
            bits |= static_cast<std::uint32_t>(run[at - runStart]) << shift;
        }

        writeWordBytes(staged.buffer, word, mask, bits);
    };

    for (const auto& run: staged.runs)
    {
        const auto* bytes = staged.bytes.data() + run.at;
        const auto start = run.offset;
        const auto end = run.offset + run.size;
        const auto firstWhole = alignTo(start, 4);
        const auto lastWhole = end / 4 * 4;

        if (firstWhole < lastWhole)
            queue.WriteBuffer(staged.buffer,
                              firstWhole,
                              bytes + (firstWhole - start),
                              toHostSize(lastWhole - firstWhole));

        const auto headWord = start / 4 * 4;

        if (headWord != start)
            partOfWord(headWord, start, std::min(end, headWord + 4), bytes, start);

        if (lastWhole != end && (lastWhole != headWord || headWord == start))
            partOfWord(lastWhole, std::max(start, lastWhole), end, bytes, start);
    }

    staged.runs.clear();
    staged.bytes.clear();

    if (staged.bytes.capacity() > 2 * stagedFlushBytes)
        staged.bytes.shrink_to_fit();
}

void WebGPUContext::flushStagedWrites()
{
    while (!stagedBuffers.empty())
        flushStaged(*stagedBuffers.back());
}

void WebGPUContext::forgetStaged(WebGPUStagedBuffer& staged)
{
    flushStaged(staged);
}

wgpu::Sampler WebGPUContext::makeSampler(const SamplerDescriptor& descriptor)
{
    if (!isValid())
        return {};

    auto info = wgpu::SamplerDescriptor {};
    info.addressModeU = toWGPUAddressMode(descriptor.addressU);
    info.addressModeV = toWGPUAddressMode(descriptor.addressV);
    info.addressModeW = toWGPUAddressMode(descriptor.addressW);
    info.minFilter = toWGPUFilter(descriptor.minFilter);
    info.magFilter = toWGPUFilter(descriptor.magFilter);
    info.mipmapFilter = descriptor.mipFilter == SamplerMipFilter::Linear
                            ? wgpu::MipmapFilterMode::Linear
                            : wgpu::MipmapFilterMode::Nearest;
    info.lodMinClamp = descriptor.lodMinClamp;
    info.lodMaxClamp = descriptor.mipFilter == SamplerMipFilter::None
                           ? 0.f
                           : std::min(descriptor.lodMaxClamp, 32.f);

    auto fullyLinear = descriptor.minFilter == SamplerFilter::Linear
                       && descriptor.magFilter == SamplerFilter::Linear
                       && descriptor.mipFilter == SamplerMipFilter::Linear;
    info.maxAnisotropy =
        fullyLinear
            ? static_cast<std::uint16_t>(std::clamp(descriptor.maxAnisotropy, 1, 16))
            : 1;

    if (descriptor.compare)
        info.compare = toWGPUCompare(*descriptor.compare);

    return device.CreateSampler(&info);
}

wgpu::Sampler WebGPUContext::getSampler(TextureSampling sampling)
{
    auto& sampler = samplers[static_cast<std::size_t>(samplingIndex(sampling))];

    if (sampler == nullptr)
        sampler = makeSampler(SamplerDescriptor::from(sampling));

    return sampler;
}

const wgpu::Buffer& WebGPUContext::getEmptyBuffer(bool writable)
{
    auto& buffer = writable ? emptyWritableBuffer : emptyBuffer;

    if (buffer == nullptr && isValid())
    {
        auto descriptor = wgpu::BufferDescriptor {};
        descriptor.size = emptyBufferBytes;
        descriptor.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::Storage
                           | wgpu::BufferUsage::CopyDst;
        buffer = device.CreateBuffer(&descriptor);
    }

    return buffer;
}

wgpu::TextureView WebGPUContext::getEmptyTextureView(const WebGPUBinding& binding)
{
    const auto key = emptyViewKey(binding);

    for (const auto& [name, view]: emptyViews)
        if (name == key)
            return view;

    if (!isValid())
        return {};

    auto descriptor = wgpu::TextureDescriptor {};
    descriptor.format = emptyTextureFormat(binding);
    descriptor.size = {
        1, 1, static_cast<std::uint32_t>(layersOf(binding.dimension))};
    descriptor.dimension = binding.dimension == wgpu::TextureViewDimension::e3D
                               ? wgpu::TextureDimension::e3D
                               : wgpu::TextureDimension::e2D;
    descriptor.sampleCount = binding.multisampled ? 4u : 1u;
    descriptor.usage = binding.kind == WebGPUBindingKind::StorageTexture
                           ? wgpu::TextureUsage::StorageBinding
                           : wgpu::TextureUsage::TextureBinding;

    if (binding.multisampled)
        descriptor.usage |= wgpu::TextureUsage::RenderAttachment;

    auto texture = device.CreateTexture(&descriptor);

    auto viewDescriptor = wgpu::TextureViewDescriptor {};
    viewDescriptor.dimension = binding.dimension;
    auto view = texture.CreateView(&viewDescriptor);

    emptyViews.create(key, view);
    return view;
}

wgpu::Sampler WebGPUContext::getEmptySampler(wgpu::SamplerBindingType type)
{
    auto& sampler = type == wgpu::SamplerBindingType::Comparison ? emptyComparison
                                                                 : emptyFiltering;

    if (sampler == nullptr && isValid())
    {
        auto descriptor = SamplerDescriptor {};

        if (type == wgpu::SamplerBindingType::Comparison)
            descriptor.compare = CompareFunction::LessEqual;

        sampler = makeSampler(descriptor);
    }

    return sampler;
}

WebGPUBindingLayout
    WebGPUContext::makeBindingLayout(const Vector<WebGPUBinding>& bindings,
                                     bool compute)
{
    auto layout = WebGPUBindingLayout {};
    layout.bindings = bindings;

    if (!isValid())
        return layout;

    auto entries = Vector<wgpu::BindGroupLayoutEntry> {};

    for (const auto& binding: bindings)
    {
        auto entry = layoutEntryFor(binding, compute);

        // A render program's uniform block moves on every draw; with a dynamic
        // offset the draw passes where, and the bind group can stay.
        if (!compute && binding.kind == WebGPUBindingKind::UniformBuffer
            && binding.binding == webgpuUniformBinding)
        {
            entry.buffer.hasDynamicOffset = true;
            layout.dynamicBinding = binding.binding;
        }

        entries.add(entry);
    }

    auto groupDescriptor = wgpu::BindGroupLayoutDescriptor {};
    groupDescriptor.entryCount = entries.getSize();
    groupDescriptor.entries = entries.data();
    layout.group = device.CreateBindGroupLayout(&groupDescriptor);

    auto pipelineDescriptor = wgpu::PipelineLayoutDescriptor {};
    pipelineDescriptor.bindGroupLayoutCount = 1;
    pipelineDescriptor.bindGroupLayouts = &layout.group;
    layout.pipeline = device.CreatePipelineLayout(&pipelineDescriptor);

    return layout;
}

void WebGPUContext::waitIdle()
{
    if (!isValid() || !webgpuCanWait())
        return;

    auto done = false;

    queue.OnSubmittedWorkDone(wgpu::CallbackMode::AllowSpontaneous,
                              [&done](wgpu::QueueWorkDoneStatus, wgpu::StringView)
                              { webgpuWake(done); });

    webgpuWaitUntil(done);
}

bool WebGPUContext::succeeds(const std::function<void()>& block,
                             std::string* message,
                             const std::shared_ptr<WebGPURefusal>& refusal)
{
    if (!isValid())
        return false;

    device.PushErrorScope(wgpu::ErrorFilter::Validation);
    block();

    if (!webgpuCanWait())
    {
        eacpWebGPUPopScopeLater(new std::shared_ptr<WebGPURefusal>(
            refusal != nullptr
                ? refusal
                : std::make_shared<WebGPURefusal>(WebGPURefusal {"an object"})));
        return true;
    }

    auto done = false;
    auto failed = false;

    device.PopErrorScope(
        wgpu::CallbackMode::AllowSpontaneous,
        [&](wgpu::PopErrorScopeStatus, wgpu::ErrorType type, wgpu::StringView text)
        {
            failed = type != wgpu::ErrorType::NoError;

            if (failed && message != nullptr)
                *message = std::string(text.data, text.length);

            webgpuWake(done);
        });

    webgpuWaitUntil(done);

    if (failed && refusal != nullptr)
        refusal->refused = true;

    return !failed;
}

void WebGPUContext::writeWordBytes(const wgpu::Buffer& buffer,
                                   std::uint64_t wordOffset,
                                   std::uint32_t mask,
                                   std::uint32_t bits)
{
    if (!isValid() || buffer == nullptr)
        return;

    if (wordBytesPipeline == nullptr)
    {
        auto descriptor = wgpu::ComputePipelineDescriptor {};
        descriptor.compute.module = makeWgslModule(device, wordBytesSource);
        descriptor.compute.entryPoint = wgpu::StringView {"main", 4};
        wordBytesPipeline = device.CreateComputePipeline(&descriptor);
    }

    // A storage bind starts on the device's offset grid, so the word is
    // reached from the grid line at or below it.
    const auto grid =
        std::max<std::uint64_t>(limits.minStorageBufferOffsetAlignment, 4);
    const auto bindOffset = wordOffset / grid * grid;

    const auto edit = std::array<std::uint32_t, 4> {
        static_cast<std::uint32_t>((wordOffset - bindOffset) / 4), mask, bits, 0};

    auto editDescriptor = wgpu::BufferDescriptor {};
    editDescriptor.size = sizeof(edit);
    editDescriptor.usage = wgpu::BufferUsage::Uniform;
    editDescriptor.mappedAtCreation = true;
    auto editBuffer = device.CreateBuffer(&editDescriptor);
    std::memcpy(
        editBuffer.GetMappedRange(0, sizeof(edit)), edit.data(), sizeof(edit));
    editBuffer.Unmap();

    auto entries = std::array<wgpu::BindGroupEntry, 2> {};
    entries[0].binding = 0;
    entries[0].buffer = buffer;
    entries[0].offset = bindOffset;
    entries[0].size = wordOffset - bindOffset + 4;
    entries[1].binding = 1;
    entries[1].buffer = editBuffer;
    entries[1].size = sizeof(edit);

    auto groupDescriptor = wgpu::BindGroupDescriptor {};
    groupDescriptor.layout = wordBytesPipeline.GetBindGroupLayout(0);
    groupDescriptor.entryCount = entries.size();
    groupDescriptor.entries = entries.data();
    auto group = device.CreateBindGroup(&groupDescriptor);

    auto encoder = device.CreateCommandEncoder();
    auto pass = encoder.BeginComputePass();
    pass.SetPipeline(wordBytesPipeline);
    pass.SetBindGroup(0, group);
    pass.DispatchWorkgroups(1);
    pass.End();
    auto commands = encoder.Finish();
    queue.Submit(1, &commands);
}

WebGPUContext& getWebGPUContext(const Device& device)
{
    return *static_cast<WebGPUContext*>(device.nativeContext());
}

wgpu::TextureFormat toWGPUFormat(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::RGBA8Unorm:
            return wgpu::TextureFormat::RGBA8Unorm;
        case TextureFormat::BGRA8Unorm:
            return wgpu::TextureFormat::BGRA8Unorm;
        case TextureFormat::R8Unorm:
            return wgpu::TextureFormat::R8Unorm;
        case TextureFormat::RG8Unorm:
            return wgpu::TextureFormat::RG8Unorm;
        case TextureFormat::RGBA16Float:
            return wgpu::TextureFormat::RGBA16Float;
        case TextureFormat::RGBA32Float:
            return wgpu::TextureFormat::RGBA32Float;
        case TextureFormat::R32Float:
            return wgpu::TextureFormat::R32Float;
        case TextureFormat::R16Float:
            return wgpu::TextureFormat::R16Float;
        case TextureFormat::RG16Float:
            return wgpu::TextureFormat::RG16Float;
        case TextureFormat::RG32Float:
            return wgpu::TextureFormat::RG32Float;
        case TextureFormat::R16Unorm:
            return wgpu::TextureFormat::R16Unorm;
        case TextureFormat::R32Uint:
            return wgpu::TextureFormat::R32Uint;
        case TextureFormat::RGBA8UnormSrgb:
            return wgpu::TextureFormat::RGBA8UnormSrgb;
        case TextureFormat::BGRA8UnormSrgb:
            return wgpu::TextureFormat::BGRA8UnormSrgb;
        case TextureFormat::RG16Unorm:
            return wgpu::TextureFormat::RG16Unorm;
        case TextureFormat::RGBA16Unorm:
            return wgpu::TextureFormat::RGBA16Unorm;
        case TextureFormat::RGB10A2Unorm:
            return wgpu::TextureFormat::RGB10A2Unorm;
        case TextureFormat::RG11B10Float:
            return wgpu::TextureFormat::RG11B10Ufloat;
        case TextureFormat::RGB9E5Float:
            return wgpu::TextureFormat::RGB9E5Ufloat;
        case TextureFormat::R8Uint:
            return wgpu::TextureFormat::R8Uint;
        case TextureFormat::RG8Uint:
            return wgpu::TextureFormat::RG8Uint;
        case TextureFormat::RGBA8Uint:
            return wgpu::TextureFormat::RGBA8Uint;
        case TextureFormat::R16Uint:
            return wgpu::TextureFormat::R16Uint;
        case TextureFormat::RG16Uint:
            return wgpu::TextureFormat::RG16Uint;
        case TextureFormat::RGBA16Uint:
            return wgpu::TextureFormat::RGBA16Uint;
        case TextureFormat::RG32Uint:
            return wgpu::TextureFormat::RG32Uint;
        case TextureFormat::RGBA32Uint:
            return wgpu::TextureFormat::RGBA32Uint;
        case TextureFormat::R8Sint:
            return wgpu::TextureFormat::R8Sint;
        case TextureFormat::RG8Sint:
            return wgpu::TextureFormat::RG8Sint;
        case TextureFormat::RGBA8Sint:
            return wgpu::TextureFormat::RGBA8Sint;
        case TextureFormat::R16Sint:
            return wgpu::TextureFormat::R16Sint;
        case TextureFormat::RG16Sint:
            return wgpu::TextureFormat::RG16Sint;
        case TextureFormat::RGBA16Sint:
            return wgpu::TextureFormat::RGBA16Sint;
        case TextureFormat::R32Sint:
            return wgpu::TextureFormat::R32Sint;
        case TextureFormat::RG32Sint:
            return wgpu::TextureFormat::RG32Sint;
        case TextureFormat::RGBA32Sint:
            return wgpu::TextureFormat::RGBA32Sint;
        case TextureFormat::BC1RGBA:
            return wgpu::TextureFormat::BC1RGBAUnorm;
        case TextureFormat::BC2RGBA:
            return wgpu::TextureFormat::BC2RGBAUnorm;
        case TextureFormat::BC3RGBA:
            return wgpu::TextureFormat::BC3RGBAUnorm;
        case TextureFormat::BC7RGBA:
            return wgpu::TextureFormat::BC7RGBAUnorm;
        case TextureFormat::BC1RGBASrgb:
            return wgpu::TextureFormat::BC1RGBAUnormSrgb;
        case TextureFormat::BC2RGBASrgb:
            return wgpu::TextureFormat::BC2RGBAUnormSrgb;
        case TextureFormat::BC3RGBASrgb:
            return wgpu::TextureFormat::BC3RGBAUnormSrgb;
        case TextureFormat::BC7RGBASrgb:
            return wgpu::TextureFormat::BC7RGBAUnormSrgb;
        case TextureFormat::BC4RUnorm:
            return wgpu::TextureFormat::BC4RUnorm;
        case TextureFormat::BC4RSnorm:
            return wgpu::TextureFormat::BC4RSnorm;
        case TextureFormat::BC5RGUnorm:
            return wgpu::TextureFormat::BC5RGUnorm;
        case TextureFormat::BC5RGSnorm:
            return wgpu::TextureFormat::BC5RGSnorm;
        case TextureFormat::BC6HRGBUfloat:
            return wgpu::TextureFormat::BC6HRGBUfloat;
    }

    return wgpu::TextureFormat::Undefined;
}

wgpu::TextureFormat toWGPUFormat(PixelFormat format)
{
    return toWGPUFormat(textureFormatFor(format));
}

wgpu::CompareFunction toWGPUCompare(CompareFunction compare)
{
    switch (compare)
    {
        case CompareFunction::Never:
            return wgpu::CompareFunction::Never;
        case CompareFunction::Less:
            return wgpu::CompareFunction::Less;
        case CompareFunction::LessEqual:
            return wgpu::CompareFunction::LessEqual;
        case CompareFunction::Equal:
            return wgpu::CompareFunction::Equal;
        case CompareFunction::NotEqual:
            return wgpu::CompareFunction::NotEqual;
        case CompareFunction::GreaterEqual:
            return wgpu::CompareFunction::GreaterEqual;
        case CompareFunction::Greater:
            return wgpu::CompareFunction::Greater;
        case CompareFunction::Always:
            return wgpu::CompareFunction::Always;
    }

    return wgpu::CompareFunction::Always;
}

wgpu::TextureViewDimension sampledDimension(TextureType kind)
{
    switch (kind)
    {
        case TextureType::Cube:
            return wgpu::TextureViewDimension::Cube;
        case TextureType::TwoDArray:
            return wgpu::TextureViewDimension::e2DArray;
        case TextureType::CubeArray:
            return wgpu::TextureViewDimension::CubeArray;
        case TextureType::ThreeD:
            return wgpu::TextureViewDimension::e3D;
        default:
            return wgpu::TextureViewDimension::e2D;
    }
}

bool isFiltering(const SamplerDescriptor& descriptor)
{
    return descriptor.minFilter == SamplerFilter::Linear
           || descriptor.magFilter == SamplerFilter::Linear
           || descriptor.mipFilter == SamplerMipFilter::Linear;
}

bool isFiltering(TextureSampling sampling)
{
    return sampling.filter == TextureFilter::Linear;
}

WebGPUBufferData* bufferDataOf(const Buffer& buffer)
{
    auto* data = static_cast<WebGPUBufferData*>(buffer.nativeBuffer());
    return data != nullptr && data->buffer != nullptr ? data : nullptr;
}

WebGPUTextureData* textureDataOf(const Texture& texture)
{
    auto* data = static_cast<WebGPUTextureData*>(texture.nativeTexture());
    return data != nullptr && data->isValid() ? data : nullptr;
}
} // namespace eacp::GPU
