#pragma once

#include <eacp/Core/Maths/Vec.h>

namespace eacp::GPU
{
// The radical inverse of index in base, in [0, 1): Halton's sequence.
float haltonValue(int index, int base);

// Jitter positions before the sequence repeats for an upscale from inputWidth
// to outputWidth pixels: 8 x (output / input)^2, at least 8.
int temporalJitterPhaseCount(int inputWidth, int outputWidth);

// The frame's jitter in input pixels, x right and y down, each in (-0.5, 0.5):
// Halton (2, 3) from index 1, repeating every phaseCount frames.
Maths::Vec2 temporalJitter(int frameIndex, int phaseCount);

// That jitter as a clip-space offset (y up) for a width x height target: add it
// to the projection's x and y translation, so every point lands `jitter` input
// pixels away from where the unjittered projection put it.
Maths::Vec2
    temporalJitterInClipSpace(const Maths::Vec2& jitter, int width, int height);
} // namespace eacp::GPU
