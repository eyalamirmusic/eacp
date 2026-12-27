#pragma once

#include "Helpers.h"
#include "NativeKernel.h"

#include <ESIMD/ESIMD.h>
#include <ESIMD/Vector.h>
#include <ESIMD/VectorMath.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <concepts>
#include <functional>
#include <type_traits>
#include <utility>

// For the sources of native kernels, whose target links ESIMD itself.
namespace eacp::GPU::CpuCompute::Native
{
using esimd::F32;
using esimd::I32;
using esimd::Mask;
using esimd::select;
using esimd::U32;
using esimd::UniformDivisor;

inline constexpr auto laneCount = static_cast<Word>(F32::lanes);

struct ThreadRange
{
    Word begin = 0;
    Word end = 0;
};

// Removes the leading groups that share a row from `groups` and returns their
// threads along x, those at or past the extent left out.
inline ThreadRange takeThreadRow(NativeGroupRange& groups,
                                 const NativeDispatch& dispatch,
                                 Word groupWidth)
{
    auto rowLength = std::uint64_t {dispatch.groupsPerAxis[0]};
    auto extent = std::uint64_t {dispatch.extents[0]};
    auto firstGroup = groups.begin % rowLength;
    auto groupCount = std::min(rowLength - firstGroup, groups.end - groups.begin);
    auto begin = firstGroup * groupWidth;
    auto end = begin + groupCount * groupWidth;

    groups.begin += groupCount;
    return {static_cast<Word>(std::min(begin, extent)),
            static_cast<Word>(std::min(end, extent))};
}

// The leading lanes of the register starting at `thread` that are in range.
inline Word activeLanesAt(Word thread, ThreadRange threads)
{
    return std::min(threads.end - thread, laneCount);
}

// Calls body(thread, activeLanes) for every register of threads in order.
template <typename Body>
void forEachRegister(ThreadRange threads, const Body& body)
{
    constexpr auto blockLength = 4 * laneCount;
    auto thread = threads.begin;

    for (; threads.end - thread >= blockLength; thread += blockLength)
    {
        body(thread, laneCount);
        body(thread + laneCount, laneCount);
        body(thread + 2 * laneCount, laneCount);
        body(thread + 3 * laneCount, laneCount);
    }

    for (; thread < threads.end; thread += laneCount)
        body(thread, activeLanesAt(thread, threads));
}

inline Word uniformWord(const NativeDispatch& dispatch, int word)
{
    return dispatch.uniforms[static_cast<std::size_t>(word)];
}

inline F32 uniformFloat(const NativeDispatch& dispatch, int word)
{
    return F32::broadcast(std::bit_cast<float>(uniformWord(dispatch, word)));
}

inline U32 uniformUInt(const NativeDispatch& dispatch, int word)
{
    return U32::broadcast(uniformWord(dispatch, word));
}

inline I32 uniformInt(const NativeDispatch& dispatch, int word)
{
    return uniformUInt(dispatch, word).asSigned();
}

// Dividing by it, or taking the remainder, gives zero for a uniform of zero.
inline UniformDivisor uniformDivisor(const NativeDispatch& dispatch, int word)
{
    return UniformDivisor {uniformWord(dispatch, word)};
}

inline I32 negateWhere(I32 signs, I32 value)
{
    return (value ^ signs) - signs;
}

// As UniformDivisor, for signed registers and the Int whose bits it is given.
struct SignedUniformDivisor
{
    explicit SignedUniformDivisor(Word bits)
        : signs(I32::broadcast(isNegative(bits) ? -1 : 0))
        , magnitude(isNegative(bits) ? Word {0} - bits : bits)
    {
    }

    static bool isNegative(Word bits) { return (bits >> 31) != 0; }

    friend I32 operator/(I32 a, const SignedUniformDivisor& b)
    {
        auto dividendSigns = a >> 31;
        auto quotient = negateWhere(dividendSigns, a).asUnsigned() / b.magnitude;
        return negateWhere(dividendSigns ^ b.signs, quotient.asSigned());
    }

    friend I32 operator%(I32 a, const SignedUniformDivisor& b)
    {
        auto dividendSigns = a >> 31;
        auto remainder = negateWhere(dividendSigns, a).asUnsigned() % b.magnitude;
        return negateWhere(dividendSigns, remainder.asSigned());
    }

    I32 signs;
    UniformDivisor magnitude;
};

inline SignedUniformDivisor signedUniformDivisor(const NativeDispatch& dispatch,
                                                 int word)
{
    return SignedUniformDivisor {uniformWord(dispatch, word)};
}

inline float* floatsOf(NativeSlot slot)
{
    return static_cast<float*>(static_cast<void*>(slot.data));
}

inline bool holdsAllLanes(NativeSlot slot, Word firstElement)
{
    return std::uint64_t {firstElement} + laneCount <= slot.count;
}

inline Mask leadingLanes(Word activeLanes)
{
    return Mask::firstLanes(static_cast<int>(activeLanes));
}

// Calls visit(lane) for each active lane in ascending order.
template <typename Visit>
void forEachActiveLane(Mask active, const Visit& visit)
{
    for (auto lanes = active.bits(); lanes != 0; lanes &= lanes - 1)
        visit(std::countr_zero(lanes));
}

template <typename Vector>
Vector fromFloatBits(F32 value)
{
    if constexpr (std::is_same_v<Vector, U32>)
        return value.asUnsigned();
    else if constexpr (std::is_same_v<Vector, I32>)
        return value.asSigned();
    else
        return value;
}

inline F32 floatBitsOf(F32 value)
{
    return value;
}

inline F32 floatBitsOf(U32 value)
{
    return F32::fromBits(value);
}

inline F32 floatBitsOf(I32 value)
{
    return F32::fromBits(value.asUnsigned());
}

// Lane k is element firstElement + k modulo 2^32, as a kernel's index wraps.
inline F32 loadEachLane(NativeSlot slot, Word firstElement)
{
    float values[laneCount] {};

    for (auto lane = Word {0}; lane < laneCount; ++lane)
    {
        auto element = firstElement + lane;

        if (element < slot.count)
            values[lane] = floatsOf(slot)[element];
    }

    return F32::load(values);
}

inline void storeEachLane(NativeSlot slot, Word firstElement, F32 value, Mask active)
{
    float values[laneCount];
    F32::store(values, value);

    forEachActiveLane(active,
                      [&](int lane)
                      {
                          auto element = firstElement + static_cast<Word>(lane);

                          if (element < slot.count)
                              floatsOf(slot)[element] = values[lane];
                      });
}

// Consecutive elements, one per lane; an element past the slot reads zero.
template <typename Vector = F32>
Vector loadLanes(NativeSlot slot, Word firstElement)
{
    if (holdsAllLanes(slot, firstElement)) [[likely]]
        return fromFloatBits<Vector>(F32::load(floatsOf(slot) + firstElement));

    return fromFloatBits<Vector>(loadEachLane(slot, firstElement));
}

inline bool areConsecutiveFrom(Word first, U32 elements)
{
    return (elements == U32::laneIndices(first)).all();
}

// Lane k is the element at lane k of `elements`; one past the slot reads zero.
template <typename Vector = F32>
Vector gatherLanes(NativeSlot slot, U32 elements)
{
    Word indices[laneCount];
    U32::store(indices, elements);
    auto first = indices[0];

    if (holdsAllLanes(slot, first) && areConsecutiveFrom(first, elements))
        return fromFloatBits<Vector>(F32::load(floatsOf(slot) + first));

    auto isInSlot = elements < U32::broadcast(slot.count);
    return fromFloatBits<Vector>(esimd::gather(floatsOf(slot), elements, isInSlot));
}

template <typename T>
concept LaneRegister = std::same_as<T, F32> || std::same_as<T, I32>
                       || std::same_as<T, U32> || std::same_as<T, Mask>;

inline Mask areDifferent(Mask left, Mask right)
{
    return (left | right).andNot(left & right);
}

inline Mask areEqual(Mask left, Mask right)
{
    return ~areDifferent(left, right);
}

// Assigns `value` in the active lanes; the others keep what they hold.
template <LaneRegister Register>
void assign(Register& variable, Register value, Mask active)
{
    variable = select(active, value, variable);
}

// Lane k is the element at lane k of `elements`; an inactive lane, or one past
// the slot, is zero and reads no memory.
template <typename Vector = F32>
Vector gatherActive(NativeSlot slot, U32 elements, Mask active)
{
    auto isInSlot = elements < U32::broadcast(slot.count);
    return fromFloatBits<Vector>(
        esimd::gather(floatsOf(slot), elements, active & isInSlot));
}

// A vector's components are registers, and a matrix's are its columns.
template <typename Component>
struct LanePair
{
    Component x;
    Component y;
};

template <typename Component>
struct LaneTriple
{
    Component x;
    Component y;
    Component z;
};

template <typename Component>
struct LaneQuad
{
    Component x;
    Component y;
    Component z;
    Component w;
};

using Float2Lanes = LanePair<F32>;
using Float3Lanes = LaneTriple<F32>;
using Float4Lanes = LaneQuad<F32>;
using Int2Lanes = LanePair<I32>;
using Int3Lanes = LaneTriple<I32>;
using Int4Lanes = LaneQuad<I32>;
using UInt2Lanes = LanePair<U32>;
using UInt3Lanes = LaneTriple<U32>;
using UInt4Lanes = LaneQuad<U32>;
using Bool2Lanes = LanePair<Mask>;
using Bool3Lanes = LaneTriple<Mask>;
using Bool4Lanes = LaneQuad<Mask>;

// Named columns first, as Float2x3 is.
using Float2x2Lanes = LanePair<Float2Lanes>;
using Float2x3Lanes = LanePair<Float3Lanes>;
using Float2x4Lanes = LanePair<Float4Lanes>;
using Float3x2Lanes = LaneTriple<Float2Lanes>;
using Float3x3Lanes = LaneTriple<Float3Lanes>;
using Float3x4Lanes = LaneTriple<Float4Lanes>;
using Float4x2Lanes = LaneQuad<Float2Lanes>;
using Float4x3Lanes = LaneQuad<Float3Lanes>;
using Float4x4Lanes = LaneQuad<Float4Lanes>;

template <typename T>
inline constexpr int widthOf = 1;

template <typename Component>
inline constexpr int widthOf<LanePair<Component>> = 2;

template <typename Component>
inline constexpr int widthOf<LaneTriple<Component>> = 3;

template <typename Component>
inline constexpr int widthOf<LaneQuad<Component>> = 4;

// A matrix is one too, a vector of its columns.
template <typename T>
concept LaneVector = (widthOf<T> > 1);

template <LaneVector Vector>
using ComponentOf = decltype(Vector::x);

template <typename T>
struct Innermost
{
    using Type = T;
};

template <LaneVector Vector>
struct Innermost<Vector> : Innermost<ComponentOf<Vector>>
{
};

template <typename T>
using RegisterOf = typename Innermost<T>::Type;

template <typename T>
concept FloatVector = LaneVector<T> && std::same_as<ComponentOf<T>, F32>;

template <typename T>
concept FloatMatrix = LaneVector<T> && FloatVector<ComponentOf<T>>;

template <typename Vector, typename Component>
struct Rebound;

template <template <typename> typename Shape, typename From, typename To>
struct Rebound<Shape<From>, To>
{
    using Type = Shape<To>;
};

// The vector of as many components, each a `Component`.
template <LaneVector Vector, typename Component>
using SameWidth = typename Rebound<Vector, Component>::Type;

template <int component, LaneRegister Register>
Register componentOf(Register scalar)
{
    return scalar;
}

template <int component, LaneVector Vector>
ComponentOf<Vector> componentOf(const Vector& vector)
{
    if constexpr (component == 0)
        return vector.x;
    else if constexpr (component == 1)
        return vector.y;
    else if constexpr (component == 2)
        return vector.z;
    else
        return vector.w;
}

template <int component, typename Function, typename... Operands>
auto applyAt(Function function, const Operands&... operands)
{
    return function(componentOf<component>(operands)...);
}

// Each component of the result is `function` of that component of every operand,
// a register standing for all of them.
template <LaneVector Vector, typename Function, typename... Operands>
Vector applyEach(Function function, const Operands&... operands)
{
    if constexpr (widthOf<Vector> == 2)
        return {applyAt<0>(function, operands...),
                applyAt<1>(function, operands...)};
    else if constexpr (widthOf<Vector> == 3)
        return {applyAt<0>(function, operands...),
                applyAt<1>(function, operands...),
                applyAt<2>(function, operands...)};
    else
        return {applyAt<0>(function, operands...),
                applyAt<1>(function, operands...),
                applyAt<2>(function, operands...),
                applyAt<3>(function, operands...)};
}

// combine(combine(x, y), z) and so on through the components.
template <typename Combine, LaneVector Vector>
ComponentOf<Vector> foldComponents(Combine combine, const Vector& vector)
{
    auto folded = combine(vector.x, vector.y);

    if constexpr (widthOf<Vector> > 2)
        folded = combine(folded, vector.z);

    if constexpr (widthOf<Vector> > 3)
        folded = combine(folded, vector.w);

    return folded;
}

template <typename T>
inline constexpr int registerCountOf = 1;

template <LaneVector Vector>
inline constexpr int registerCountOf<Vector> =
    widthOf<Vector> * registerCountOf<ComponentOf<Vector>>;

// A vector's components, or a matrix's columns, are consecutive words.
template <typename Value>
Value uniformLanes(const NativeDispatch& dispatch, int word)
{
    if constexpr (LaneRegister<Value>)
        return fromFloatBits<Value>(uniformFloat(dispatch, word));
    else
    {
        using Component = ComponentOf<Value>;
        auto componentAt = [&](int component)
        {
            return uniformLanes<Component>(
                dispatch, word + component * registerCountOf<Component>);
        };

        if constexpr (widthOf<Value> == 2)
            return Value {componentAt(0), componentAt(1)};
        else if constexpr (widthOf<Value> == 3)
            return Value {componentAt(0), componentAt(1), componentAt(2)};
        else
            return Value {
                componentAt(0), componentAt(1), componentAt(2), componentAt(3)};
    }
}

template <typename Vector, typename Scalar>
concept RegisterBeside =
    LaneVector<Vector> && std::same_as<RegisterOf<Vector>, Scalar>;

// Two vectors or matrices of one type, or one and a register of its elements'
// type in either order.
template <typename Left, typename Right>
concept LaneVectorPair =
    (LaneVector<Left> && std::same_as<Left, Right>) || RegisterBeside<Left, Right>
    || RegisterBeside<Right, Left>;

template <typename Left, typename Right>
using WiderOf = std::conditional_t<LaneVector<Left>, Left, Right>;

template <typename Left, typename Right>
using ComparisonOf = SameWidth<WiderOf<Left, Right>, Mask>;

template <LaneVector Vector>
Vector operator-(const Vector& value)
{
    return applyEach<Vector>(std::negate<> {}, value);
}

template <LaneVector Vector>
Vector operator~(const Vector& value)
{
    return applyEach<Vector>(std::bit_not<> {}, value);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right> operator+(const Left& left, const Right& right)
{
    return applyEach<WiderOf<Left, Right>>(std::plus<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right> operator-(const Left& left, const Right& right)
{
    return applyEach<WiderOf<Left, Right>>(std::minus<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right> operator*(const Left& left, const Right& right)
{
    return applyEach<WiderOf<Left, Right>>(std::multiplies<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right> operator/(const Left& left, const Right& right)
{
    return applyEach<WiderOf<Left, Right>>(std::divides<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right> operator&(const Left& left, const Right& right)
{
    return applyEach<WiderOf<Left, Right>>(std::bit_and<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right> operator|(const Left& left, const Right& right)
{
    return applyEach<WiderOf<Left, Right>>(std::bit_or<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right> operator^(const Left& left, const Right& right)
{
    return applyEach<WiderOf<Left, Right>>(std::bit_xor<> {}, left, right);
}

// Shift amounts are modulo 32, as the registers' are.
template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right> operator<<(const Left& left, const Right& right)
{
    return applyEach<WiderOf<Left, Right>>(
        [](auto a, auto b) { return a << b; }, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right> operator>>(const Left& left, const Right& right)
{
    return applyEach<WiderOf<Left, Right>>(
        [](auto a, auto b) { return a >> b; }, left, right);
}

template <LaneVector Vector>
Vector operator<<(const Vector& value, int amount)
{
    return applyEach<Vector>([amount](auto a) { return a << amount; }, value);
}

template <LaneVector Vector>
Vector operator>>(const Vector& value, int amount)
{
    return applyEach<Vector>([amount](auto a) { return a >> amount; }, value);
}

template <typename T>
concept LaneDivisor =
    std::same_as<T, UniformDivisor> || std::same_as<T, SignedUniformDivisor>;

template <LaneVector Vector, LaneDivisor Divisor>
Vector operator/(const Vector& value, const Divisor& divisor)
{
    return applyEach<Vector>([&](auto a) { return a / divisor; }, value);
}

template <LaneVector Vector, LaneDivisor Divisor>
Vector operator%(const Vector& value, const Divisor& divisor)
{
    return applyEach<Vector>([&](auto a) { return a % divisor; }, value);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
ComparisonOf<Left, Right> operator<(const Left& left, const Right& right)
{
    return applyEach<ComparisonOf<Left, Right>>(std::less<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
ComparisonOf<Left, Right> operator<=(const Left& left, const Right& right)
{
    return applyEach<ComparisonOf<Left, Right>>(std::less_equal<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
ComparisonOf<Left, Right> operator>(const Left& left, const Right& right)
{
    return applyEach<ComparisonOf<Left, Right>>(std::greater<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
ComparisonOf<Left, Right> operator>=(const Left& left, const Right& right)
{
    return applyEach<ComparisonOf<Left, Right>>(
        std::greater_equal<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
ComparisonOf<Left, Right> operator==(const Left& left, const Right& right)
{
    return applyEach<ComparisonOf<Left, Right>>(std::equal_to<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
ComparisonOf<Left, Right> operator!=(const Left& left, const Right& right)
{
    return applyEach<ComparisonOf<Left, Right>>(std::not_equal_to<> {}, left, right);
}

template <typename Left, typename Right>
    requires LaneVectorPair<Left, Right>
WiderOf<Left, Right>
    select(Mask condition, const Left& whenTrue, const Right& whenFalse)
{
    return applyEach<WiderOf<Left, Right>>([condition](auto a, auto b)
                                           { return select(condition, a, b); },
                                           whenTrue,
                                           whenFalse);
}

template <LaneVector Vector>
void assign(Vector& variable, const Vector& value, Mask active)
{
    variable = select(active, value, variable);
}

inline Mask anyOf(Mask value)
{
    return value;
}

template <LaneVector Vector>
Mask anyOf(const Vector& value)
{
    return foldComponents(std::bit_or<> {}, value);
}

inline Mask allOf(Mask value)
{
    return value;
}

template <LaneVector Vector>
Mask allOf(const Vector& value)
{
    return foldComponents(std::bit_and<> {}, value);
}

template <LaneVector Vector>
SameWidth<Vector, F32> toFloat(const Vector& value)
{
    return applyEach<SameWidth<Vector, F32>>([](auto a) { return a.toFloat(); },
                                             value);
}

template <LaneVector Vector>
SameWidth<Vector, I32> toSigned(const Vector& value)
{
    return applyEach<SameWidth<Vector, I32>>([](auto a) { return a.toSigned(); },
                                             value);
}

template <LaneVector Vector>
SameWidth<Vector, U32> toUnsigned(const Vector& value)
{
    return applyEach<SameWidth<Vector, U32>>([](auto a) { return a.toUnsigned(); },
                                             value);
}

template <LaneVector Vector>
SameWidth<Vector, F32> floatBitsOf(const Vector& value)
{
    return applyEach<SameWidth<Vector, F32>>([](auto a) { return floatBitsOf(a); },
                                             value);
}

template <LaneVector Vector>
SameWidth<Vector, I32> asSigned(const Vector& value)
{
    return applyEach<SameWidth<Vector, I32>>([](auto a) { return a.asSigned(); },
                                             value);
}

template <LaneVector Vector>
SameWidth<Vector, U32> asUnsigned(const Vector& value)
{
    return applyEach<SameWidth<Vector, U32>>([](auto a) { return a.asUnsigned(); },
                                             value);
}

inline F32 mix(F32 from, F32 to, F32 amount)
{
    return from + (to - from) * amount;
}

inline F32 inverseSqrt(F32 value)
{
    return F32::broadcast(1.f) / F32::sqrt(value);
}

// Halves round away from zero, as std::round rounds them.
inline F32 roundHalfAway(F32 value)
{
    auto one = F32::broadcast(1.f);
    auto whole = F32::trunc(value);
    auto isHalfOrMore = F32::abs(value - whole) >= F32::broadcast(0.5f);
    auto awayFromZero = select(value < F32::zero(), -one, one);
    return select(isHalfOrMore, whole + awayFromZero, whole);
}

// Always below one, even where the subtraction rounds up to it.
inline F32 fractionOf(F32 value)
{
    auto fraction = value - F32::floor(value);
    return select(
        fraction >= F32::broadcast(1.f), F32::broadcast(0x1.fffffep-1f), fraction);
}

// A zero keeps its sign, and a NaN gives zero.
inline F32 signOf(F32 value)
{
    auto one = F32::broadcast(1.f);
    auto zeroOrNegative = select(value < F32::zero(), -one, value);
    auto ofNumber = select(value > F32::zero(), one, zeroOrNegative);
    return select(value == value, ofNumber, F32::zero());
}

// One where either operand is NaN.
inline F32 stepAt(F32 edge, F32 value)
{
    return select(value < edge, F32::zero(), F32::broadcast(1.f));
}

// `high` where the bounds are inverted.
inline F32 clampBetween(F32 value, F32 low, F32 high)
{
    return F32::fmin(F32::fmax(value, low), high);
}

inline F32 smoothBetween(F32 edge0, F32 edge1, F32 value)
{
    auto t = clampBetween(
        (value - edge0) / (edge1 - edge0), F32::zero(), F32::broadcast(1.f));
    return t * t * (F32::broadcast(3.f) - F32::broadcast(2.f) * t);
}

// a * b + c, rounded once on every CPU.
inline F32 fuseMultiplyAdd(F32 a, F32 b, F32 c)
{
#if defined(ESIMD_VECTOR_NEON) || defined(ESIMD_VECTOR_AVX512)                      \
    || defined(ESIMD_VECTOR_AVX2_FMA)
    return c.fma(a, b);
#else
    float factors[laneCount];
    float multipliers[laneCount];
    float results[laneCount];
    F32::store(factors, a);
    F32::store(multipliers, b);
    F32::store(results, c);

    for (auto lane = Word {0}; lane < laneCount; ++lane)
        results[lane] = std::fma(factors[lane], multipliers[lane], results[lane]);

    return F32::load(results);
#endif
}

inline std::array<float, laneCount> lanesOf(F32 value)
{
    auto lanes = std::array<float, laneCount> {};
    F32::store(lanes.data(), value);
    return lanes;
}

inline std::array<Word, laneCount> lanesOf(U32 value)
{
    auto lanes = std::array<Word, laneCount> {};
    U32::store(lanes.data(), value);
    return lanes;
}

inline std::array<std::int32_t, laneCount> lanesOf(I32 value)
{
    auto lanes = std::array<std::int32_t, laneCount> {};
    I32::store(lanes.data(), value);
    return lanes;
}

// Lane k is `function` of lane k of every operand. `Vector` is F32 or U32.
template <typename Vector = F32, typename Function, typename... Operands>
Vector mapEachLane(Function function, Operands... operands)
{
    using Result = std::conditional_t<std::is_same_v<Vector, F32>, float, Word>;
    Result results[laneCount];

    auto mapLanes = [&](const auto&... lanes)
    {
        for (auto lane = std::size_t {0}; lane < laneCount; ++lane)
            results[lane] = function(lanes[lane]...);
    };

    mapLanes(lanesOf(operands)...);
    return Vector::load(results);
}

inline U32 unsignedQuotient(U32 dividend, U32 divisor)
{
    return mapEachLane<U32>(divideUnsigned, dividend, divisor);
}

inline U32 unsignedRemainder(U32 dividend, U32 divisor)
{
    return mapEachLane<U32>(remainderUnsigned, dividend, divisor);
}

inline I32 signedQuotient(I32 dividend, I32 divisor)
{
    auto divide = [](std::int32_t a, std::int32_t b)
    { return static_cast<Word>(divideSigned(a, b)); };

    return mapEachLane<U32>(divide, dividend, divisor).asSigned();
}

inline I32 signedRemainder(I32 dividend, I32 divisor)
{
    auto divide = [](std::int32_t a, std::int32_t b)
    { return static_cast<Word>(remainderSigned(a, b)); };

    return mapEachLane<U32>(divide, dividend, divisor).asSigned();
}

// The functions of a register are `static` like the ESIMD ones they call, which a
// function that files share must not. Call them from an unnamed namespace.
static inline F32 sineOf(F32 value)
{
    return esimd::fastSin(value);
}

static inline F32 cosineOf(F32 value)
{
    return esimd::fastCos(value);
}

static inline F32 tangentOf(F32 value)
{
    return esimd::tan(value);
}

inline F32 arcSineOf(F32 value)
{
    return mapEachLane([](float x) { return std::asin(x); }, value);
}

inline F32 arcCosineOf(F32 value)
{
    return mapEachLane([](float x) { return std::acos(x); }, value);
}

static inline F32 arcTangentOf(F32 value)
{
    return esimd::atan(value);
}

static inline F32 arcTangentOfRatio(F32 y, F32 x)
{
    return esimd::atan2(y, x);
}

inline F32 hyperbolicSineOf(F32 value)
{
    return mapEachLane([](float x) { return std::sinh(x); }, value);
}

inline F32 hyperbolicCosineOf(F32 value)
{
    return mapEachLane([](float x) { return std::cosh(x); }, value);
}

static inline F32 hyperbolicTangentOf(F32 value)
{
    return esimd::tanh(value);
}

inline F32 areaSineOf(F32 value)
{
    return mapEachLane([](float x) { return std::asinh(x); }, value);
}

inline F32 areaCosineOf(F32 value)
{
    return mapEachLane([](float x) { return std::acosh(x); }, value);
}

inline F32 areaTangentOf(F32 value)
{
    return mapEachLane([](float x) { return std::atanh(x); }, value);
}

static inline F32 exponentialOf(F32 value)
{
    return esimd::exp(value);
}

static inline F32 powerOfTwo(F32 exponent)
{
    return esimd::exp2(exponent);
}

static inline F32 logarithmOf(F32 value)
{
    return esimd::log(value);
}

static inline F32 binaryLogarithmOf(F32 value)
{
    return esimd::log2(value);
}

static inline F32 decimalLogarithmOf(F32 value)
{
    return esimd::log10(value);
}

static inline F32 powerOf(F32 base, F32 exponent)
{
    return esimd::pow(base, exponent);
}

inline F32 errorFunctionOf(F32 value)
{
    return mapEachLane(errorFunction, value);
}

inline F32 complementaryErrorFunctionOf(F32 value)
{
    return mapEachLane(complementaryErrorFunction, value);
}

inline F32 roundedToHalf(F32 value)
{
    return mapEachLane(quantizeToF16, value);
}

// The threads a kernel split at its math calls takes through all of its passes
// at a time.
inline constexpr auto blockLanes = Word {64};
static_assert(blockLanes % laneCount == 0);

// Calls body(firstThread, threadCount) for every block of threads in order.
template <typename Body>
void forEachBlock(ThreadRange threads, const Body& body)
{
    while (threads.begin < threads.end)
    {
        auto threadCount = std::min(threads.end - threads.begin, blockLanes);
        body(threads.begin, threadCount);
        threads.begin += threadCount;
    }
}

// A value for each thread of a block, loaded and stored a register at a time.
template <typename Value>
struct BlockRow
{
    Value load(Word lane) const
    {
        return fromFloatBits<Value>(F32::load(floats + lane));
    }

    void store(Word lane, Value value)
    {
        F32::store(floats + lane, floatBitsOf(value));
    }

    alignas(64) float floats[blockLanes];
};

template <>
struct BlockRow<Mask>
{
    Mask load(Word lane) const { return words.load(lane) != U32::broadcast(0u); }

    void store(Word lane, Mask value)
    {
        words.store(lane, select(value, U32::broadcast(1u), U32::broadcast(0u)));
    }

    BlockRow<U32> words;
};

template <LaneVector Vector>
struct BlockRow<Vector>
{
    using Components = std::make_index_sequence<std::size_t {widthOf<Vector>}>;

    Vector load(Word lane) const
    {
        return [&]<std::size_t... component>(std::index_sequence<component...>)
        { return Vector {rows[component].load(lane)...}; }(Components {});
    }

    // A register is stored as every component.
    template <typename Value>
    void store(Word lane, const Value& value)
    {
        [&]<std::size_t... component>(std::index_sequence<component...>)
        {
            (rows[component].store(lane,
                                   componentOf<static_cast<int>(component)>(value)),
             ...);
        }(Components {});
    }

    BlockRow<ComponentOf<Vector>> rows[widthOf<Vector>];
};

using FloatRowFunction = void (*)(const float* in, float* out, int count);
using FloatRowPairFunction = void (*)(const float* left,
                                      const float* right,
                                      float* out,
                                      int count);

// Replaces the first `count` lanes of `row` by the function of them.
inline void mapRow(FloatRowFunction function, BlockRow<F32>& row, Word count)
{
    function(row.floats, row.floats, static_cast<int>(count));
}

template <FloatVector Vector>
void mapRow(FloatRowFunction function, BlockRow<Vector>& row, Word count)
{
    for (auto& component: row.rows)
        mapRow(function, component, count);
}

// As mapRow, of the lanes of `row` and those of `right`.
inline void zipRows(FloatRowPairFunction function,
                    BlockRow<F32>& row,
                    const BlockRow<F32>& right,
                    Word count)
{
    function(row.floats, right.floats, row.floats, static_cast<int>(count));
}

template <FloatVector Vector>
void zipRows(FloatRowPairFunction function,
             BlockRow<Vector>& row,
             const BlockRow<Vector>& right,
             Word count)
{
    for (auto component = 0; component < widthOf<Vector>; ++component)
        zipRows(function, row.rows[component], right.rows[component], count);
}

template <FloatVector Vector>
F32 dotProduct(const Vector& a, const Vector& b)
{
    return foldComponents(std::plus<> {}, a * b);
}

// The products below sum in ascending order, as dotProduct does.
template <FloatMatrix Matrix, FloatVector Vector>
    requires(widthOf<Matrix> == widthOf<Vector>)
ComponentOf<Matrix> matrixTimesVector(const Matrix& matrix, const Vector& vector)
{
    return foldComponents(std::plus<> {},
                          applyEach<Matrix>(std::multiplies<> {}, matrix, vector));
}

template <FloatVector Vector, FloatMatrix Matrix>
    requires std::same_as<Vector, ComponentOf<Matrix>>
SameWidth<Matrix, F32> vectorTimesMatrix(const Vector& vector, const Matrix& matrix)
{
    return applyEach<SameWidth<Matrix, F32>>(
        [&](const Vector& column) { return dotProduct(vector, column); }, matrix);
}

template <FloatMatrix Left, FloatMatrix Right>
SameWidth<Right, ComponentOf<Left>> matrixTimesMatrix(const Left& left,
                                                      const Right& right)
{
    return applyEach<SameWidth<Right, ComponentOf<Left>>>(
        [&](const ComponentOf<Right>& column)
        { return matrixTimesVector(left, column); },
        right);
}

template <int row, FloatMatrix Matrix>
SameWidth<Matrix, F32> rowOf(const Matrix& matrix)
{
    return applyEach<SameWidth<Matrix, F32>>([](const ComponentOf<Matrix>& column)
                                             { return componentOf<row>(column); },
                                             matrix);
}

template <FloatMatrix Matrix>
SameWidth<ComponentOf<Matrix>, SameWidth<Matrix, F32>>
    transposeOf(const Matrix& matrix)
{
    constexpr auto rows = widthOf<ComponentOf<Matrix>>;

    if constexpr (rows == 2)
        return {rowOf<0>(matrix), rowOf<1>(matrix)};
    else if constexpr (rows == 3)
        return {rowOf<0>(matrix), rowOf<1>(matrix), rowOf<2>(matrix)};
    else
        return {
            rowOf<0>(matrix), rowOf<1>(matrix), rowOf<2>(matrix), rowOf<3>(matrix)};
}

// Lane k is the column at lane k of `index`, clamped into the matrix's.
template <FloatMatrix Matrix, LaneRegister Index>
ComponentOf<Matrix> columnAt(const Matrix& matrix, Index index)
{
    auto column = matrix.x;
    assign(column, matrix.y, index >= Index::broadcast(1));

    if constexpr (widthOf<Matrix> > 2)
        assign(column, matrix.z, index >= Index::broadcast(2));

    if constexpr (widthOf<Matrix> > 3)
        assign(column, matrix.w, index >= Index::broadcast(3));

    return column;
}

inline F32 determinantOf(const Float2x2Lanes& matrix)
{
    return matrix.x.x * matrix.y.y - matrix.y.x * matrix.x.y;
}

inline F32 determinantOf(const Float3x3Lanes& matrix)
{
    const auto& [a, b, c] = matrix;
    auto first = a.x * determinantOf(Float2x2Lanes {{b.y, b.z}, {c.y, c.z}});
    auto second = b.x * determinantOf(Float2x2Lanes {{a.y, a.z}, {c.y, c.z}});
    auto third = c.x * determinantOf(Float2x2Lanes {{a.y, a.z}, {b.y, b.z}});
    return first - second + third;
}

inline F32 determinantOf(const Float4x4Lanes& matrix)
{
    auto belowFirst = [](const Float4Lanes& column)
    { return Float3Lanes {column.y, column.z, column.w}; };

    const auto& [a, b, c, d] = matrix;
    auto [e, f, g, h] = applyEach<LaneQuad<Float3Lanes>>(belowFirst, matrix);
    auto first = a.x * determinantOf(Float3x3Lanes {f, g, h});
    auto second = b.x * determinantOf(Float3x3Lanes {e, g, h});
    auto third = c.x * determinantOf(Float3x3Lanes {e, f, h});
    auto fourth = d.x * determinantOf(Float3x3Lanes {e, f, g});
    return first - second + third - fourth;
}

template <FloatVector Vector>
F32 lengthOf(const Vector& value)
{
    return F32::sqrt(dotProduct(value, value));
}

template <FloatVector Vector>
F32 distanceBetween(const Vector& a, const Vector& b)
{
    return lengthOf(a - b);
}

// NaN in every component where the length is zero.
template <FloatVector Vector>
Vector directionOf(const Vector& value)
{
    return value * inverseSqrt(dotProduct(value, value));
}

inline Float3Lanes crossProduct(const Float3Lanes& a, const Float3Lanes& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

template <FloatVector Vector>
Vector reflectAbout(const Vector& incident, const Vector& normal)
{
    auto cosine = dotProduct(normal, incident);
    return incident - F32::broadcast(2.f) * cosine * normal;
}

// Zero past the angle of total internal reflection.
template <FloatVector Vector>
Vector refractThrough(const Vector& incident, const Vector& normal, F32 eta)
{
    auto one = F32::broadcast(1.f);
    auto cosine = dotProduct(normal, incident);
    auto k = one - eta * eta * (one - cosine * cosine);
    auto refracted = eta * incident - (eta * cosine + F32::sqrt(k)) * normal;
    return select(k < F32::zero(), F32::zero(), refracted);
}

// Negated too where the reference is at a right angle to the incident vector.
template <FloatVector Vector>
Vector turnAgainst(const Vector& normal,
                   const Vector& incident,
                   const Vector& reference)
{
    auto isFacing = dotProduct(reference, incident) < F32::zero();
    return select(isFacing, normal, -normal);
}

template <typename Register>
Register
    gatherComponent(NativeSlot slot, U32 firstElements, Word component, Mask active)
{
    return gatherActive<Register>(
        slot, firstElements + U32::broadcast(component), active);
}

// Two consecutive elements per lane, each read as gatherActive reads it.
template <typename Register = F32>
LanePair<Register> gatherTwoActive(NativeSlot slot, U32 firstElements, Mask active)
{
    return {gatherActive<Register>(slot, firstElements, active),
            gatherComponent<Register>(slot, firstElements, 1, active)};
}

// Three consecutive elements per lane, each read as gatherActive reads it.
template <typename Register = F32>
LaneTriple<Register>
    gatherThreeActive(NativeSlot slot, U32 firstElements, Mask active)
{
    return {gatherActive<Register>(slot, firstElements, active),
            gatherComponent<Register>(slot, firstElements, 1, active),
            gatherComponent<Register>(slot, firstElements, 2, active)};
}

inline bool holdsFourAtEachLane(NativeSlot slot, U32 firstElements)
{
    constexpr auto largestOffset = Word {0x7fffffff};

    if (slot.count < 4)
        return false;

    auto lastFirst = std::min(slot.count - 4, largestOffset);
    return (firstElements <= U32::broadcast(lastFirst)).all();
}

// Four consecutive elements per lane, each component checked against the slot by
// itself. Inactive lanes hold unspecified values.
template <typename Register = F32>
LaneQuad<Register> gatherFourActive(NativeSlot slot, U32 firstElements, Mask active)
{
    if (holdsFourAtEachLane(slot, firstElements)) [[likely]]
    {
        std::int32_t offsets[laneCount];
        I32::store(offsets, firstElements.asSigned());
        auto fours = esimd::loadFours(floatsOf(slot), offsets);
        return {fromFloatBits<Register>(fours[0]),
                fromFloatBits<Register>(fours[1]),
                fromFloatBits<Register>(fours[2]),
                fromFloatBits<Register>(fours[3])};
    }

    return {gatherActive<Register>(slot, firstElements, active),
            gatherComponent<Register>(slot, firstElements, 1, active),
            gatherComponent<Register>(slot, firstElements, 2, active),
            gatherComponent<Register>(slot, firstElements, 3, active)};
}

inline U32 bitsOf(U32 value)
{
    return value;
}

inline U32 bitsOf(I32 value)
{
    return value.asUnsigned();
}

template <typename Vector>
Vector fromBits(U32 bits)
{
    if constexpr (std::is_same_v<Vector, I32>)
        return bits.asSigned();
    else
        return bits;
}

// `function` takes and returns Words, whatever the operands' signs.
template <typename Function, LaneRegister Register, typename... Operands>
Register mapEachWord(Function function, Register value, Operands... operands)
{
    return fromBits<Register>(
        mapEachLane<U32>(function, bitsOf(value), bitsOf(operands)...));
}

template <typename Function, LaneVector Vector, typename... Operands>
Vector
    mapEachWord(Function function, const Vector& value, const Operands&... operands)
{
    return applyEach<Vector>([function](auto... components)
                             { return mapEachWord(function, components...); },
                             value,
                             operands...);
}

inline U32 leadingBitOf(U32 value)
{
    return mapEachLane<U32>([](Word word) { return firstLeadingBit(word); }, value);
}

inline I32 leadingBitOf(I32 value)
{
    auto find = [](std::int32_t number)
    { return static_cast<Word>(firstLeadingBit(number)); };

    return mapEachLane<U32>(find, value).asSigned();
}

template <LaneVector Vector>
Vector leadingBitOf(const Vector& value)
{
    return applyEach<Vector>([](auto a) { return leadingBitOf(a); }, value);
}

inline U32 bitFieldOf(U32 value, U32 offset, U32 count)
{
    auto extract = [](Word word, Word first, Word length)
    { return extractBits(word, first, length); };

    return mapEachLane<U32>(extract, value, offset, count);
}

inline I32 bitFieldOf(I32 value, U32 offset, U32 count)
{
    auto extract = [](std::int32_t number, Word first, Word length)
    { return static_cast<Word>(extractBits(number, first, length)); };

    return mapEachLane<U32>(extract, value, offset, count).asSigned();
}

template <LaneVector Vector>
Vector bitFieldOf(const Vector& value, U32 offset, U32 count)
{
    return applyEach<Vector>([](auto a, U32 first, U32 length)
                             { return bitFieldOf(a, first, length); },
                             value,
                             offset,
                             count);
}

template <typename Function, typename Register>
U32 packEachLane(Function function, const LanePair<Register>& value)
{
    auto pack = [function](auto x, auto y) { return function(std::array {x, y}); };
    return mapEachLane<U32>(pack, value.x, value.y);
}

template <typename Function, typename Register>
U32 packEachLane(Function function, const LaneQuad<Register>& value)
{
    auto pack = [function](auto x, auto y, auto z, auto w)
    { return function(std::array {x, y, z, w}); };

    return mapEachLane<U32>(pack, value.x, value.y, value.z, value.w);
}

// `function` gives the components of one lane from its word.
template <FloatVector Vector, typename Function>
Vector unpackEachLane(Function function, U32 bits)
{
    constexpr auto width = std::tuple_size_v<decltype(function(Word {}))>;
    float components[width][laneCount];
    auto words = lanesOf(bits);

    for (auto lane = std::size_t {0}; lane < laneCount; ++lane)
    {
        auto values = function(words[lane]);

        for (auto which = std::size_t {0}; which < width; ++which)
            components[which][lane] = values[which];
    }

    if constexpr (std::is_same_v<Vector, Float2Lanes>)
        return {F32::load(components[0]), F32::load(components[1])};
    else
        return {F32::load(components[0]),
                F32::load(components[1]),
                F32::load(components[2]),
                F32::load(components[3])};
}

// Calls visit(word, lane), the word a std::atomic_ref, for the element at each
// active lane in ascending order, leaving out those past the slot.
template <typename Visit>
void forEachAtomic(NativeSlot slot, U32 elements, Mask active, const Visit& visit)
{
    Word indices[laneCount];
    U32::store(indices, elements);
    auto* words = static_cast<Word*>(static_cast<void*>(slot.data));

    forEachActiveLane(active,
                      [&](int lane)
                      {
                          if (indices[lane] < slot.count)
                              visit(std::atomic_ref<Word> {words[indices[lane]]},
                                    lane);
                      });
}

// Relaxed, as every atomic here; an inactive lane, or one past the slot, is zero.
template <typename Vector = U32>
Vector atomicLoad(NativeSlot slot, U32 elements, Mask active)
{
    Word values[laneCount] {};

    forEachAtomic(slot,
                  elements,
                  active,
                  [&](std::atomic_ref<Word> word, int lane)
                  { values[lane] = word.load(std::memory_order_relaxed); });

    return fromBits<Vector>(U32::load(values));
}

template <typename Vector>
void atomicStore(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    Word stored[laneCount];
    U32::store(stored, bitsOf(values));

    forEachAtomic(slot,
                  elements,
                  active,
                  [&](std::atomic_ref<Word> word, int lane)
                  { word.store(stored[lane], std::memory_order_relaxed); });
}

// Lane k is what operation(word, operand) returns for the element at lane k of
// `elements`: its value from before. An inactive lane, or one past the slot, is
// zero.
template <typename Vector, typename Operation>
Vector applyAtomic(NativeSlot slot,
                   U32 elements,
                   Vector values,
                   Mask active,
                   const Operation& operation)
{
    Word operands[laneCount];
    Word previous[laneCount] {};
    U32::store(operands, bitsOf(values));

    forEachAtomic(slot,
                  elements,
                  active,
                  [&](std::atomic_ref<Word> word, int lane)
                  { previous[lane] = operation(word, operands[lane]); });

    return fromBits<Vector>(U32::load(previous));
}

template <typename Vector>
Vector atomicAdd(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(
        slot,
        elements,
        values,
        active,
        [](std::atomic_ref<Word> word, Word operand)
        { return word.fetch_add(operand, std::memory_order_relaxed); });
}

template <typename Vector>
Vector atomicSub(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(
        slot,
        elements,
        values,
        active,
        [](std::atomic_ref<Word> word, Word operand)
        { return word.fetch_sub(operand, std::memory_order_relaxed); });
}

template <typename Vector>
Vector atomicAnd(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(
        slot,
        elements,
        values,
        active,
        [](std::atomic_ref<Word> word, Word operand)
        { return word.fetch_and(operand, std::memory_order_relaxed); });
}

template <typename Vector>
Vector atomicOr(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(
        slot,
        elements,
        values,
        active,
        [](std::atomic_ref<Word> word, Word operand)
        { return word.fetch_or(operand, std::memory_order_relaxed); });
}

template <typename Vector>
Vector atomicXor(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(
        slot,
        elements,
        values,
        active,
        [](std::atomic_ref<Word> word, Word operand)
        { return word.fetch_xor(operand, std::memory_order_relaxed); });
}

template <typename Vector>
Vector atomicExchange(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(
        slot,
        elements,
        values,
        active,
        [](std::atomic_ref<Word> word, Word operand)
        { return word.exchange(operand, std::memory_order_relaxed); });
}

// Writes the leading `activeLanes`; an element past the slot is dropped.
inline void
    storeLanes(NativeSlot slot, Word firstElement, F32 value, Word activeLanes)
{
    if (activeLanes == laneCount && holdsAllLanes(slot, firstElement)) [[likely]]
        F32::store(floatsOf(slot) + firstElement, value);
    else
        storeEachLane(slot, firstElement, value, leadingLanes(activeLanes));
}

inline void
    storeLanes(NativeSlot slot, Word firstElement, U32 value, Word activeLanes)
{
    storeLanes(slot, firstElement, F32::fromBits(value), activeLanes);
}

inline void
    storeLanes(NativeSlot slot, Word firstElement, I32 value, Word activeLanes)
{
    storeLanes(slot, firstElement, value.asUnsigned(), activeLanes);
}

// Writes consecutive elements, one per active lane; one past the slot is
// dropped. Leaves the memory of the other lanes untouched.
inline void storeActive(NativeSlot slot, Word firstElement, F32 value, Mask active)
{
    if (holdsAllLanes(slot, firstElement)) [[likely]]
        esimd::storeMasked(floatsOf(slot) + firstElement, value, active);
    else
        storeEachLane(slot, firstElement, value, active);
}

inline void storeActive(NativeSlot slot, Word firstElement, U32 value, Mask active)
{
    storeActive(slot, firstElement, F32::fromBits(value), active);
}

inline void storeActive(NativeSlot slot, Word firstElement, I32 value, Mask active)
{
    storeActive(slot, firstElement, value.asUnsigned(), active);
}

// Writes each active lane to the element at its lane of `elements`, in ascending
// order, so the highest of several lanes naming one element stays; an element
// past the slot is dropped.
inline void scatterActive(NativeSlot slot, U32 elements, F32 value, Mask active)
{
    auto isInSlot = elements < U32::broadcast(slot.count);
    esimd::scatter(floatsOf(slot), elements, value, active & isInSlot);
}

inline void scatterActive(NativeSlot slot, U32 elements, U32 value, Mask active)
{
    scatterActive(slot, elements, F32::fromBits(value), active);
}

inline void scatterActive(NativeSlot slot, U32 elements, I32 value, Mask active)
{
    scatterActive(slot, elements, value.asUnsigned(), active);
}

// Writes each active lane's components to consecutive elements, in the order and
// with the check scatterActive has for each.
template <LaneVector Vector>
void scatterVector(NativeSlot slot,
                   U32 firstElements,
                   const Vector& value,
                   Mask active)
{
    constexpr auto width = widthOf<Vector>;
    Word indices[laneCount];
    float values[width][laneCount];
    U32::store(indices, firstElements);
    F32::store(values[0], floatBitsOf(value.x));
    F32::store(values[1], floatBitsOf(value.y));

    if constexpr (width > 2)
        F32::store(values[2], floatBitsOf(value.z));

    if constexpr (width > 3)
        F32::store(values[3], floatBitsOf(value.w));

    auto store = [&](int lane)
    {
        for (auto which = 0; which < width; ++which)
        {
            auto element = indices[lane] + static_cast<Word>(which);

            if (element < slot.count)
                floatsOf(slot)[element] = values[which][lane];
        }
    };

    forEachActiveLane(active, store);
}
} // namespace eacp::GPU::CpuCompute::Native
