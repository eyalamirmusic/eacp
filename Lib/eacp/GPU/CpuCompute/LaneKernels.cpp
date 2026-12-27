// Compiled once per instruction set, so an inline function or a template from
// outside ESIMD would be shared between them: everything here has internal
// linkage.
#include "LaneKernels.h"

#include <ESIMD/KernelTiers.h>
#include <ESIMD/Vector.h>

namespace eacp::GPU::CpuCompute::LaneRows
{
namespace
{
using esimd::F32;
using esimd::I32;
using esimd::Mask;
using esimd::U32;

using Map = LaneKernels::Map;
using Zip = LaneKernels::Zip;
using Zip3 = LaneKernels::Zip3;

struct Operand
{
    operator F32() const { return F32::fromBits(bits); }
    operator I32() const { return bits.asSigned(); }
    operator U32() const { return bits; }

    U32 bits;
};

U32 toBits(F32 value)
{
    return value.asUnsigned();
}

U32 toBits(I32 value)
{
    return value.asUnsigned();
}

U32 toBits(U32 value)
{
    return value;
}

U32 toBits(Mask mask)
{
    return esimd::select(mask, U32::broadcast(0xFFFFFFFFu), U32::broadcast(0u));
}

template <typename Block>
void fillRow(Word* out, int count, Block block)
{
    auto valueAt = [&](int first)
    {
        return toBits(block([first](const Word* row)
                            { return Operand {U32::load(row + first)}; }));
    };

    constexpr auto unrolled = 4 * U32::lanes;
    auto lane = 0;

    for (; lane + unrolled <= count; lane += unrolled)
    {
        auto first = valueAt(lane);
        auto second = valueAt(lane + U32::lanes);
        auto third = valueAt(lane + 2 * U32::lanes);
        auto fourth = valueAt(lane + 3 * U32::lanes);

        U32::store(out + lane, first);
        U32::store(out + lane + U32::lanes, second);
        U32::store(out + lane + 2 * U32::lanes, third);
        U32::store(out + lane + 3 * U32::lanes, fourth);
    }

    for (; lane + U32::lanes <= count; lane += U32::lanes)
        U32::store(out + lane, valueAt(lane));

    auto rest = count - lane;

    if (rest > 0)
        esimd::storePartial(
            out + lane,
            toBits(
                block([lane, rest](const Word* row)
                      { return Operand {esimd::loadPartial(row + lane, rest)}; })),
            rest);
}

template <typename Operation>
Map map(Operation)
{
    return [](Word* out, const Word* a, int count) noexcept
    { fillRow(out, count, [a](auto load) { return Operation {}(load(a)); }); };
}

template <typename Operation>
Zip zip(Operation)
{
    return [](Word* out, const Word* a, const Word* b, int count) noexcept
    {
        fillRow(out,
                count,
                [a, b](auto load) { return Operation {}(load(a), load(b)); });
    };
}

template <typename Operation>
Zip3 zip3(Operation)
{
    return [](Word* out,
              const Word* a,
              const Word* b,
              const Word* c,
              int count) noexcept
    {
        fillRow(out,
                count,
                [a, b, c](auto load)
                { return Operation {}(load(a), load(b), load(c)); });
    };
}

template <typename Operation>
Zip update(Operation)
{
    return [](Word* out, const Word* a, const Word* b, int count) noexcept
    {
        fillRow(out,
                count,
                [out, a, b](auto load)
                { return Operation {}(load(out), load(a), load(b)); });
    };
}

template <typename Vector>
void setRelations(Zip (&compare)[LaneKernels::relations])
{
    compare[0] = zip([](Vector a, Vector b) { return a < b; });
    compare[1] = zip([](Vector a, Vector b) { return a <= b; });
    compare[2] = zip([](Vector a, Vector b) { return a > b; });
    compare[3] = zip([](Vector a, Vector b) { return a >= b; });
    compare[4] = zip([](Vector a, Vector b) { return a == b; });
    compare[5] = zip([](Vector a, Vector b) { return a != b; });
}

#if defined(ESIMD_VECTOR_AVX2) || defined(ESIMD_VECTOR_AVX512)                      \
    || defined(ESIMD_VECTOR_NEON)
constexpr auto fusesMultiplyAdd = true;
#else
constexpr auto fusesMultiplyAdd = false;
#endif

F32 clampLanes(F32 x, F32 low, F32 high)
{
    return F32::fmin(F32::fmax(x, low), high);
}

F32 fusedLanes(F32 a, F32 b, F32 c)
{
    if constexpr (fusesMultiplyAdd)
    {
        return c.fma(a, b);
    }
    else
    {
        float lanes[3][F32::lanes];
        F32::store(lanes[0], a);
        F32::store(lanes[1], b);
        F32::store(lanes[2], c);

        for (auto lane = 0; lane < F32::lanes; ++lane)
            lanes[0][lane] = ::fmaf(lanes[0][lane], lanes[1][lane], lanes[2][lane]);

        return F32::load(lanes[0]);
    }
}

// Halves away from zero.
F32 roundLanes(F32 x)
{
#if defined(ESIMD_VECTOR_NEON)
    return {vrndaq_f32(x.v)};
#else
    auto whole = F32::trunc(x);
    auto signBit = x.asUnsigned() & U32::broadcast(0x80000000u);
    auto awayFromZero = F32::fromBits(signBit | F32::broadcast(1.f).asUnsigned());

    return esimd::select(
        F32::abs(x - whole) >= F32::broadcast(0.5f), whole + awayFromZero, whole);
#endif
}

F32 fractLanes(F32 x)
{
    auto result = x - F32::floor(x);
    return esimd::select(
        result >= F32::broadcast(1.f), F32::broadcast(0x1.fffffep-1f), result);
}

F32 signLanes(F32 x)
{
    auto zeroOrNaN = esimd::select(x == x, x, F32::zero());
    auto notPositive =
        esimd::select(x < F32::zero(), F32::broadcast(-1.f), zeroOrNaN);
    return esimd::select(x > F32::zero(), F32::broadcast(1.f), notPositive);
}

F32 smoothstepLanes(F32 edge0, F32 edge1, F32 x)
{
    auto t =
        clampLanes((x - edge0) / (edge1 - edge0), F32::zero(), F32::broadcast(1.f));
    return t * t * (F32::broadcast(3.f) - F32::broadcast(2.f) * t);
}

F32 stepLanes(F32 edge, F32 x)
{
    return esimd::select(x < edge, F32::zero(), F32::broadcast(1.f));
}

U32 pickBits(U32 mask, U32 whenSet, U32 whenClear)
{
    return (whenSet & mask) | (whenClear & ~mask);
}

void setFloatRows(LaneKernels& kernels)
{
    kernels.negateF = map([](F32 a) { return -a; });
    kernels.absF = map([](F32 a) { return F32::abs(a); });
    kernels.signF = map([](F32 a) { return signLanes(a); });
    kernels.sqrt = map([](F32 a) { return F32::sqrt(a); });
    kernels.reciprocalSqrt =
        map([](F32 a) { return F32::broadcast(1.f) / F32::sqrt(a); });
    kernels.floor = map([](F32 a) { return F32::floor(a); });
    kernels.ceil = map([](F32 a) { return F32::ceil(a); });
    kernels.trunc = map([](F32 a) { return F32::trunc(a); });
    kernels.round = map([](F32 a) { return roundLanes(a); });
    kernels.fract = map([](F32 a) { return fractLanes(a); });

    kernels.addF = zip([](F32 a, F32 b) { return a + b; });
    kernels.subtractF = zip([](F32 a, F32 b) { return a - b; });
    kernels.multiplyF = zip([](F32 a, F32 b) { return a * b; });
    kernels.divideF = zip([](F32 a, F32 b) { return a / b; });
    kernels.minF = zip([](F32 a, F32 b) { return F32::fmin(a, b); });
    kernels.maxF = zip([](F32 a, F32 b) { return F32::fmax(a, b); });
    kernels.step = zip([](F32 edge, F32 x) { return stepLanes(edge, x); });

    kernels.clamp =
        zip3([](F32 x, F32 low, F32 high) { return clampLanes(x, low, high); });
    kernels.mix = zip3([](F32 a, F32 b, F32 t) { return a + (b - a) * t; });
    kernels.smoothstep = zip3([](F32 edge0, F32 edge1, F32 x)
                              { return smoothstepLanes(edge0, edge1, x); });
    kernels.fusedMultiplyAdd =
        zip3([](F32 a, F32 b, F32 c) { return fusedLanes(a, b, c); });

    kernels.addProduct = update([](F32 sum, F32 a, F32 b) { return sum + a * b; });
    kernels.subtractProduct =
        update([](F32 sum, F32 a, F32 b) { return sum - a * b; });
    kernels.addSquaredDifference =
        update([](F32 sum, F32 a, F32 b) { return sum + (a - b) * (a - b); });
}

void setIntegerRows(LaneKernels& kernels)
{
    kernels.negateI = map([](U32 a) { return U32::broadcast(0u) - a; });
    kernels.absS = map(
        [](I32 a) { return esimd::select(a < I32::zero(), I32::zero() - a, a); });
    kernels.bitNot = map([](U32 a) { return ~a; });

    kernels.addI = zip([](U32 a, U32 b) { return a + b; });
    kernels.subtractI = zip([](U32 a, U32 b) { return a - b; });
    kernels.multiplyI = zip([](U32 a, U32 b) { return a * b; });
    kernels.bitAnd = zip([](U32 a, U32 b) { return a & b; });
    kernels.bitOr = zip([](U32 a, U32 b) { return a | b; });
    kernels.bitXor = zip([](U32 a, U32 b) { return a ^ b; });
    kernels.equalBits = zip([](U32 a, U32 b) { return ~(a ^ b); });
    kernels.shiftLeft = zip([](U32 a, U32 b) { return a << b; });
    kernels.shiftRightU = zip([](U32 a, U32 b) { return a >> b; });
    kernels.shiftRightS = zip([](I32 a, I32 b) { return a >> b; });
    kernels.minU = zip([](U32 a, U32 b) { return U32::min(a, b); });
    kernels.maxU = zip([](U32 a, U32 b) { return U32::max(a, b); });
    kernels.minS = zip([](I32 a, I32 b) { return I32::min(a, b); });
    kernels.maxS = zip([](I32 a, I32 b) { return I32::max(a, b); });
}

void setConversionRows(LaneKernels& kernels)
{
    kernels.floatFromU = map([](U32 a) { return a.toFloat(); });
    kernels.floatFromS = map([](I32 a) { return a.toFloat(); });
    kernels.floatFromMask = map(
        [](U32 a)
        {
            return esimd::select(
                a != U32::broadcast(0u), F32::broadcast(1.f), F32::zero());
        });
    kernels.uintFromF = map([](F32 a) { return a.toUnsigned(); });
    kernels.intFromF = map([](F32 a) { return a.toSigned(); });
}

LaneKernels makeKernels()
{
    auto kernels = LaneKernels {};
    kernels.lanes = U32::lanes;

    setFloatRows(kernels);
    setIntegerRows(kernels);
    setConversionRows(kernels);

    setRelations<F32>(kernels.compareF);
    setRelations<U32>(kernels.compareU);
    setRelations<I32>(kernels.compareS);

    kernels.select = zip3([](U32 mask, U32 whenSet, U32 whenClear)
                          { return pickBits(mask, whenSet, whenClear); });
    kernels.blend = update([](U32 kept, U32 value, U32 mask)
                           { return pickBits(mask, value, kept); });

    return kernels;
}
} // namespace
} // namespace eacp::GPU::CpuCompute::LaneRows

namespace esimd
{
eacp::GPU::CpuCompute::LaneKernels
    exportKernel(KernelFor<eacp::GPU::CpuCompute::LaneKernels, ThisTier>) noexcept
{
    return eacp::GPU::CpuCompute::LaneRows::makeKernels();
}
} // namespace esimd
