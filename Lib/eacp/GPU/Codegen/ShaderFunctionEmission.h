#pragma once

#include "ShaderDialect.h"

namespace eacp::GPU::ShaderEmission
{
// Transitively, each once, every callee ahead of its callers.
Vector<int> findCalledFunctions(const ShaderGraph& graph, const Vector<int>& roots);

void appendFunctionBodyRoots(const ShaderGraph& graph, Vector<int>& roots);

std::string getFunctionName(const ShaderGraph& graph, int function);

// MSL's module-scope arguments of a call of `function`, in parameter order.
Vector<std::string> getMetalFunctionArguments(const ShaderGraph& graph,
                                              int function);

// In the order given.
std::string printFunctionDefinitions(const ShaderGraph& graph,
                                     Backend backend,
                                     const Vector<int>& functions);
} // namespace eacp::GPU::ShaderEmission
