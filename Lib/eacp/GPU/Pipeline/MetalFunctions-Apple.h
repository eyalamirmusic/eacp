#pragma once

#import <Metal/Metal.h>

#include "../Shader/PipelineConstants.h"

#include <string>

namespace eacp::GPU
{
class ShaderLibrary;
enum class CompareFunction;
} // namespace eacp::GPU

namespace eacp::GPU::Detail
{
MTLCompareFunction toMetalCompareFunction(CompareFunction compare);

// Returned +1 (the caller releases it), or nil. Specialised with `constants`.
id<MTLFunction> makeMetalFunction(const ShaderLibrary& library,
                                  const std::string& name,
                                  const PipelineConstants& constants);
} // namespace eacp::GPU::Detail
