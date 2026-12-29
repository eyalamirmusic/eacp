#pragma once

#include <ESIMD/Vector.h>

// The float builtins that are more than one register operation, the same bits in
// the interpreter and in native kernels. Internal linkage, as in
// ESIMD/VectorMath.h: call them from code that has it too.
namespace eacp::GPU::CpuCompute::LaneMath
{
using esimd::F32;

static inline F32 clamp(F32 x, F32 low, F32 high)
{
    return F32::fmin(F32::fmax(x, low), high);
}

static inline F32 inverseSqrt(F32 x)
{
    return F32::broadcast(1.f) / F32::sqrt(x);
}

static inline F32 fract(F32 x)
{
    auto result = x - F32::floor(x);
    return esimd::select(
        result >= F32::broadcast(1.f), F32::broadcast(0x1.fffffep-1f), result);
}

static inline F32 sign(F32 x)
{
    auto zeroOrNaN = esimd::select(x == x, x, F32::zero());
    auto notPositive =
        esimd::select(x < F32::zero(), F32::broadcast(-1.f), zeroOrNaN);
    return esimd::select(x > F32::zero(), F32::broadcast(1.f), notPositive);
}

static inline F32 smoothstep(F32 edge0, F32 edge1, F32 x)
{
    auto t = clamp((x - edge0) / (edge1 - edge0), F32::zero(), F32::broadcast(1.f));
    return t * t * (F32::broadcast(3.f) - F32::broadcast(2.f) * t);
}

static inline F32 step(F32 edge, F32 x)
{
    return esimd::select(x < edge, F32::zero(), F32::broadcast(1.f));
}

static inline F32 squaredDifference(F32 a, F32 b)
{
    auto difference = a - b;
    return difference * difference;
}

// One component of each vector; `cosine` is dot(normal, incident), and for
// faceForward dot(reference, incident).
static inline F32 reflect(F32 cosine, F32 incident, F32 normal)
{
    return incident - F32::broadcast(2.f) * cosine * normal;
}

static inline F32 refract(F32 cosine, F32 incident, F32 normal, F32 eta)
{
    auto one = F32::broadcast(1.f);
    auto k = one - eta * eta * (one - cosine * cosine);
    auto refracted = eta * incident - (eta * cosine + F32::sqrt(k)) * normal;
    return esimd::select(k < F32::zero(), F32::zero(), refracted);
}

static inline F32 faceForward(F32 cosine, F32 normal)
{
    return esimd::select(cosine < F32::zero(), normal, -normal);
}
} // namespace eacp::GPU::CpuCompute::LaneMath
