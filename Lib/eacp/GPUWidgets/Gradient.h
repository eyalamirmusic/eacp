#pragma once

#include "Common.h"

namespace eacp::GPUWidgets
{
// Clamped to the gradient's ends; stops need not be sorted.
Graphics::Color colorAt(const Graphics::LinearGradient& gradient,
                        const Graphics::Point& point);
} // namespace eacp::GPUWidgets
