#pragma once

#include "ShaderDialect.h"

namespace eacp::GPU::ShaderEmission
{
std::string getWgslHeader(const ShaderGraph& graph);

std::string getWgslHelperDefinitions(const ShaderGraph& graph);

// Struct, member, function and override names alike.
bool usesOnlyWgslIdentifiers(const ShaderGraph& graph);
} // namespace eacp::GPU::ShaderEmission
