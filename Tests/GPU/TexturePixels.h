#pragma once

#include <eacp/GPU/GPU.h>
#include <eacp/TestSupport/GPUReadback.h>

using namespace eacp::Testing;

// Whether a read-back image is `color` at (1, 1), within what 8 bits allow.
inline bool imageHolds(const eacp::Graphics::Image& image,
                       const eacp::Graphics::Color& color)
{
    return image.isValid() && isNearColor(image.at(1, 1), color, 0.01f);
}
