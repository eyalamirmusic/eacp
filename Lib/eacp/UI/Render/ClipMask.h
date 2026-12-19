#pragma once

#include "../Common.h"

#include <eacp/GPUWidgets/View/CoverageClip.h>

namespace eacp::UI
{
// Up to two masks and two rounded rects, beyond the scissor rect. Renderer
// state: changing it breaks the batch.
using ClipMask = GPUWidgets::CoverageClip;

inline bool sameClipMask(const ClipMask& a, const ClipMask& b)
{
    return a == b;
}
} // namespace eacp::UI
