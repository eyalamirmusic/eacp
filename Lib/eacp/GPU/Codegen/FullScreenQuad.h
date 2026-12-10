#pragma once

#include "MathValues.h"

namespace eacp::GPU
{
// One corner of a quad covering all of clip space, the position in [-1, 1] with
// y up: what a post-process, a blit or a ray-marched background draws, its
// fragment stage run once per pixel of the target.
struct FullScreenVertex
{
    Maths::Vec2 position;
};

// Two triangles, counter-clockwise in clip space, so front-facing and drawn
// under any cull mode but Front. `shader.setVertices(fullScreenQuad)`, with
// `vertexInput(&FullScreenVertex::position)` in define().
inline constexpr FullScreenVertex fullScreenQuad[] = {
    {{-1.f, -1.f}},
    {{1.f, -1.f}},
    {{-1.f, 1.f}},
    {{1.f, -1.f}},
    {{1.f, 1.f}},
    {{-1.f, 1.f}},
};
} // namespace eacp::GPU
