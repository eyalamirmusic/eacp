#pragma once

#include "../Shader/PipelineConstants.h"
#include "ShaderDialect.h"

namespace eacp::GPU::ShaderEmission
{
std::string getOverrideDeclarations(const ShaderGraph& graph, Backend backend);

std::string getOverrideName(const ShaderGraph& graph, int id);

std::string printOverrideLiteral(Backend backend, const PipelineConstant& value);
} // namespace eacp::GPU::ShaderEmission
