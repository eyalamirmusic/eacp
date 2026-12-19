#pragma once

#include "../Common.h"

#include <eacp/GPU/Codegen/Codegen.h>

namespace eacp::GPUWidgets
{
struct FillVertex
{
    Graphics::Point position;
};

struct GradientVertex
{
    Graphics::Point position;
    Graphics::Color color;
};
} // namespace eacp::GPUWidgets

EACP_SHADER_VALUE(eacp::Graphics::Point, Float2)
EACP_SHADER_VALUE(eacp::Graphics::Color, Float4)
