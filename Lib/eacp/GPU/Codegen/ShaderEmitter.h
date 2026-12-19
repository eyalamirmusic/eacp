#pragma once

#include "../Common.h"

#include "ShaderGraph.h"

#include <cstdint>

namespace eacp::GPU
{
std::string emitMetal(const ShaderGraph& graph);
std::string emitHlsl(const ShaderGraph& graph);

// Both render stages in one string, each behind #ifdef EACP_VERTEX /
// EACP_FRAGMENT; a kernel has one unguarded main().
std::string emitGlsl(const ShaderGraph& graph);

// Every resource in @group(0), one declaration to a line. A shader that traces
// rays gets a comment in place of a module.
std::string emitWgsl(const ShaderGraph& graph);

bool vertexReadsUniforms(const ShaderGraph& graph);
bool fragmentReadsUniforms(const ShaderGraph& graph);

// One bit per texture and sampler slot.
std::uint32_t vertexTextureSlots(const ShaderGraph& graph);

// Stops at a varying read.
Vector<int> vertexStageNodes(const ShaderGraph& graph);
Vector<int> fragmentStageNodes(const ShaderGraph& graph);

// In location order: declared varyings, then each vertex input the fragment
// stage reads directly. `attribute` is that input, -1 for a declared varying.
struct EmittedVarying
{
    ValueType type = ValueType::Float;
    Interpolation interpolation;
    int attribute = -1;
};

Vector<EmittedVarying> emittedVaryings(const ShaderGraph& graph);

bool vertexUsesImplicitDerivatives(const ShaderGraph& graph);

bool stagesReadOnlyTheirOwnVariables(const ShaderGraph& graph);
} // namespace eacp::GPU
