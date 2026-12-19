#pragma once

#include "ShaderBindings.h"
#include "ShaderDialect.h"

namespace eacp::GPU::ShaderEmission
{
std::string_view getMetalBufferType(BufferAccess access, ValueType elementType);
std::string_view getHlslBufferType(BufferAccess access, ValueType elementType);

std::string formatUniformBlock(Backend backend,
                               const Vector<ValueType>& types,
                               const Vector<std::string>& names,
                               int binding = vulkanUniformBinding);

std::string formatGlslBufferBlock(BufferAccess access,
                                  ValueType elementType,
                                  int slot,
                                  int binding);

std::string
    getMetalSlotBufferType(const ShaderGraph& graph, BufferAccess access, int slot);
std::string
    getHlslSlotBufferType(const ShaderGraph& graph, BufferAccess access, int slot);
std::string formatGlslSlotBufferBlock(const ShaderGraph& graph,
                                      BufferAccess access,
                                      int slot,
                                      int binding);

std::string_view getMetalTextureType(TextureKind kind);
std::string_view getHlslTextureType(TextureKind kind);
std::string getMetalTextureParameterType(const ShaderGraph& graph, int slot);

std::string_view getSharedElementType(const SharedArray& shared, Backend backend);
std::string getHlslTextureDeclarationType(const ShaderGraph& graph, int slot);
char getHlslTextureRegisterSpace(const ShaderGraph& graph, int slot);
std::string formatGlslTexture(const ShaderGraph& graph, int slot, int binding);

std::string_view getGlslImageFormat(TextureFormat format);
int getStorageChannelCount(TextureFormat format);
std::string getHlslStorageElementType(TextureFormat format);
std::string getHlslReadTexelType(TextureFormat format);
std::string formatHlslSamplerDeclarations(const ShaderGraph& graph);

std::string formatHlslSampler(const ShaderGraph& graph, int slot);

bool isSampledThroughSampler(const ShaderGraph& graph, int slot);
std::string_view getGlslImageType(TextureKind kind);
std::string_view getGlslSampledType(TextureKind kind, bool comparison);

std::string
    formatWgslBuffer(const ShaderGraph& graph, BufferAccess access, int slot);

// A sampler slot's declaration, or a texture's with the sampler it needs.
std::string formatWgslTexture(const ShaderGraph& graph, int slot);

std::string formatBoundsGuard(DispatchRank rank, Backend backend = Backend::Metal);
} // namespace eacp::GPU::ShaderEmission
