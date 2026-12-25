#pragma once

#include "Color.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
// Positions in samples as CoreGraphics steps them, with 32 bits of fraction.
constexpr auto oneSample = 4294967296.0;
constexpr auto largestPosition = 4.0e18;

// From here on an axis is sampled without a neighbour.
constexpr auto leastNearestReduction = 4.0;

// How an axis of an image meets a pixel: the sample there and the neighbour mixed in
// by 1 / 2^shift (0 for none).
struct ImageTap
{
    int sample = 0;
    int neighbour = 0;
    int shift = 0;
};

struct NeighbourShare
{
    int side = 0;
    int shift = 0;
};

// The least share, which an unscaled axis leaves out.
constexpr auto smallestShift = 4;

inline NeighbourShare neighbourAt(std::int64_t position)
{
    constexpr NeighbourShare byTopFourBits[] = {{-1, 1},
                                                {-1, 2},
                                                {-1, 2},
                                                {-1, 3},
                                                {-1, 3},
                                                {-1, 4},
                                                {-1, 4},
                                                {0, 0},
                                                {0, 0},
                                                {1, 4},
                                                {1, 4},
                                                {1, 3},
                                                {1, 3},
                                                {1, 2},
                                                {1, 2},
                                                {1, 1}};
    return byTopFourBits[(position >> 28) & 15];
}

// Rounded before any addition: no compiler fuses it into one.
inline double product(double a, double b)
{
    volatile auto rounded = a * b;
    return rounded;
}

inline std::int64_t toPosition(double samples)
{
    auto position = std::floor(samples * oneSample);
    return (std::int64_t) std::clamp(position, -largestPosition, largestPosition);
}

inline std::uint8_t mixByte(int sample, int neighbour, int shift)
{
    return (std::uint8_t) (sample - (sample >> shift) + (neighbour >> shift));
}

inline Rgba8 mixSamples(Rgba8 sample, Rgba8 neighbour, int shift)
{
    return {mixByte(sample.r, neighbour.r, shift),
            mixByte(sample.g, neighbour.g, shift),
            mixByte(sample.b, neighbour.b, shift),
            mixByte(sample.a, neighbour.a, shift)};
}
} // namespace eacp::Canvas
