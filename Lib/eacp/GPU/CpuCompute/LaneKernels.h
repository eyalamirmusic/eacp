#pragma once

#include "Word.h"

namespace eacp::GPU::CpuCompute
{
// The interpreter's operations over whole rows, compiled once per instruction
// set. An operand row is the output row itself or does not overlap it.
struct LaneKernels
{
    using Map = void (*)(Word* out, const Word* a, int count) noexcept;
    using Zip = void (*)(Word* out,
                         const Word* a,
                         const Word* b,
                         int count) noexcept;
    using Zip3 = void (*)(
        Word* out, const Word* a, const Word* b, const Word* c, int count) noexcept;

    int lanes;

    Map negateF;
    Map absF;
    Map signF;
    Map sqrt;
    Map reciprocalSqrt;
    Map floor;
    Map ceil;
    Map trunc;
    Map round;
    Map fract;

    Zip addF;
    Zip subtractF;
    Zip multiplyF;
    Zip divideF;
    Zip step;

    // Lanes::minimum and Lanes::maximum, bit for bit, except that on ARM a
    // signalling NaN gives a quiet NaN. clamp is minF(maxF(a, b), c).
    Zip minF;
    Zip maxF;
    Zip3 clamp;

    Zip3 mix;
    Zip3 smoothstep;
    Zip3 fusedMultiplyAdd;

    // out + a * b, out - a * b and out + (a - b) * (a - b), rounded after each
    // operation.
    Zip addProduct;
    Zip subtractProduct;
    Zip addSquaredDifference;

    // out = LaneMath's function of (out, a, b), (out, a, b, c) and (a, b).
    Zip reflect;
    Zip3 refract;
    Zip faceForward;

    Map negateI;
    Map absS;
    Map bitNot;

    Zip addI;
    Zip subtractI;
    Zip multiplyI;
    Zip bitAnd;
    Zip bitOr;
    Zip bitXor;
    Zip equalBits;
    Zip shiftLeft;
    Zip shiftRightU;
    Zip shiftRightS;
    Zip minU;
    Zip maxU;
    Zip minS;
    Zip maxS;

    // Indexed by Relation.
    static constexpr auto relations = 6;
    Zip compareF[relations];
    Zip compareU[relations];
    Zip compareS[relations];

    Map floatFromU;
    Map floatFromS;
    Map floatFromMask;
    Map uintFromF;
    Map intFromF;

    // b where a is set and c elsewhere, bit by bit.
    Zip3 select;
    // a where b is set and out elsewhere, bit by bit.
    Zip blend;
};

// The widest this CPU runs.
const LaneKernels& laneKernels() noexcept;
} // namespace eacp::GPU::CpuCompute
