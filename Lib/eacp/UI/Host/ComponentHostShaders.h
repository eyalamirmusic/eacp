#pragma once

#include <eacp/GPU/Codegen/ShaderWarmUp.h>

namespace eacp::UI
{
// Shape, mesh, image, layer and glyph shaders. Clip, path and gradient programs
// still compile on first use.
void addComponentHostShaders(GPU::ShaderWarmUp& warmUp);
} // namespace eacp::UI
