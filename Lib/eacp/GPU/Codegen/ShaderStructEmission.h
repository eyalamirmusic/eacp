#pragma once

#include "ShaderDialect.h"

namespace eacp::GPU::ShaderEmission
{
std::string getStructDeclarations(const ShaderGraph& graph, Backend backend);

const std::string& getStructName(const ShaderGraph& graph, int structId);

std::string printStructConstruct(const ShaderGraph& graph,
                                 Backend backend,
                                 int structId,
                                 const std::string& members);

std::string printFieldRead(const ShaderGraph& graph,
                           Backend backend,
                           int structId,
                           int field,
                           const std::string& base);
std::string printFieldTarget(const ShaderGraph& graph,
                             int structId,
                             int field,
                             const std::string& base);

std::string getMetalStructBufferType(const ShaderGraph& graph,
                                     BufferAccess access,
                                     int slot);
std::string_view getHlslStructBufferType(BufferAccess access);

// `value` may be read more than once; field -1 stores the whole element.
std::string printHlslStructLoad(const ShaderGraph& graph,
                                int slot,
                                const std::string& index,
                                int field);
std::string printHlslStructStore(const ShaderGraph& graph,
                                 int slot,
                                 const std::string& index,
                                 int field,
                                 const std::string& value,
                                 const std::string& indent);
} // namespace eacp::GPU::ShaderEmission
