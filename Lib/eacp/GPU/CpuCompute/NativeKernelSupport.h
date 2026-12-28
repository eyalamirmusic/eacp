#pragma once

#include "LaneMath.h"
#include "NativeAtomics.h"
#include "NativeKernel.h"

#include <ESIMD/ESIMD.h>
#include <ESIMD/Vector.h>
#include <ESIMD/VectorMath.h>

#include <array>
#include <type_traits>

#if defined(__GNUC__) && !defined(__clang__)
#define EACP_INLINE_CALLS [[gnu::flatten]]
#else
#define EACP_INLINE_CALLS
#endif

// For the sources of native kernels, whose target links ESIMD itself. Internal
// linkage, since a kernel's file can be compiled for several instruction sets.
namespace eacp::GPU::CpuCompute::Native
{
namespace
{
using esimd::F32;
using esimd::I32;
using esimd::Mask;
using esimd::select;
using esimd::U32;
using esimd::UniformDivisor;

using LaneMath::clamp;
using LaneMath::faceForward;
using LaneMath::fract;
using LaneMath::fusedMultiplyAdd;
using LaneMath::inverseSqrt;
using LaneMath::reflect;
using LaneMath::refract;
using LaneMath::roundHalfAway;
using LaneMath::sign;
using LaneMath::smoothstep;
using LaneMath::squaredDifference;
using LaneMath::step;

constexpr auto laneCount = static_cast<Word>(F32::lanes);

// std::min and std::countr_zero with internal linkage (NativeAtomics.h).
template <typename T>
constexpr T lesser(T a, T b)
{
    return b < a ? b : a;
}

inline int lowestSetBit(unsigned bits)
{
#if defined(_MSC_VER) && !defined(__clang__)
    auto index = 0ul;
    _BitScanForward(&index, bits);
    return static_cast<int>(index);
#else
    return __builtin_ctz(bits);
#endif
}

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
    auto groupCount = lesser(rowLength - firstGroup, groups.end - groups.begin);
    auto begin = firstGroup * groupWidth;
    auto end = begin + groupCount * groupWidth;

    groups.begin += groupCount;
    return {static_cast<Word>(lesser(begin, extent)),
            static_cast<Word>(lesser(end, extent))};
}

// Calls body(thread, activeLanes) for every register of threads in order.
template <typename Body>
EACP_INLINE_CALLS void forEachRegister(ThreadRange threads, const Body& body)
{
    auto thread = threads.begin;

#if defined(__clang__)
    constexpr auto unrolledLength = 4 * laneCount;

    for (; threads.end - thread >= unrolledLength; thread += unrolledLength)
    {
        body(thread, laneCount);
        body(thread + laneCount, laneCount);
        body(thread + 2 * laneCount, laneCount);
        body(thread + 3 * laneCount, laneCount);
    }

    for (; thread < threads.end; thread += laneCount)
        body(thread, lesser(threads.end - thread, laneCount));
#else
    for (; threads.end - thread >= laneCount; thread += laneCount)
        body(thread, laneCount);

    if (thread < threads.end)
        body(thread, threads.end - thread);
#endif
}

// Calls body(thread, activeThreads) for every block of threads in order.
template <Word blockLength, typename Body>
EACP_INLINE_CALLS void forEachBlock(ThreadRange threads, const Body& body)
{
    static_assert(blockLength % laneCount == 0);

    for (auto thread = threads.begin; thread < threads.end;)
    {
        auto activeThreads = lesser(threads.end - thread, blockLength);
        body(thread, activeThreads);
        thread += activeThreads;
    }
}

// Calls body(lane) with the first lane of each register of a block, the last one
// possibly past the active threads in part.
template <typename Body>
void forEachBlockRegister(Word activeThreads, const Body& body)
{
    for (auto lane = Word {0}; lane < activeThreads; lane += laneCount)
        body(lane);
}

// The lanes forEachBlockRegister covers.
constexpr int wholeRegisters(Word activeThreads)
{
    return static_cast<int>((activeThreads + laneCount - 1) / laneCount * laneCount);
}

inline Word uniformWord(const NativeDispatch& dispatch, int word)
{
    return dispatch.uniforms[word];
}

inline U32 uniformUInt(const NativeDispatch& dispatch, int word)
{
    return U32::broadcast(uniformWord(dispatch, word));
}

inline F32 uniformFloat(const NativeDispatch& dispatch, int word)
{
    return F32::fromBits(uniformUInt(dispatch, word));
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
        visit(lowestSetBit(lanes));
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

// Assigns `value` in the active lanes; the others keep what they hold.
template <typename Vector>
void assign(Vector& variable, Vector value, Mask active)
{
    variable = select(active, value, variable);
}

inline void assign(Mask& variable, Mask value, Mask active)
{
    variable = (value & active) | variable.andNot(active);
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

template <typename Component>
struct Vector2Lanes
{
    Component x;
    Component y;
};

template <typename Component>
struct Vector3Lanes
{
    Component x;
    Component y;
    Component z;
};

template <typename Component>
struct Vector4Lanes
{
    Component x;
    Component y;
    Component z;
    Component w;
};

using Float2Lanes = Vector2Lanes<F32>;
using Float3Lanes = Vector3Lanes<F32>;
using Float4Lanes = Vector4Lanes<F32>;
using Int2Lanes = Vector2Lanes<I32>;
using Int3Lanes = Vector3Lanes<I32>;
using Int4Lanes = Vector4Lanes<I32>;
using UInt2Lanes = Vector2Lanes<U32>;
using UInt3Lanes = Vector3Lanes<U32>;
using UInt4Lanes = Vector4Lanes<U32>;

template <typename Component>
void assign(Vector2Lanes<Component>& variable,
            const Vector2Lanes<Component>& value,
            Mask active)
{
    assign(variable.x, value.x, active);
    assign(variable.y, value.y, active);
}

template <typename Component>
void assign(Vector3Lanes<Component>& variable,
            const Vector3Lanes<Component>& value,
            Mask active)
{
    assign(variable.x, value.x, active);
    assign(variable.y, value.y, active);
    assign(variable.z, value.z, active);
}

template <typename Component>
void assign(Vector4Lanes<Component>& variable,
            const Vector4Lanes<Component>& value,
            Mask active)
{
    assign(variable.x, value.x, active);
    assign(variable.y, value.y, active);
    assign(variable.z, value.z, active);
    assign(variable.w, value.w, active);
}

inline F32
    gatherComponent(NativeSlot slot, U32 firstElements, Word component, Mask active)
{
    return gatherActive(slot, firstElements + U32::broadcast(component), active);
}

// Two consecutive elements per lane, each read as gatherActive reads it.
inline Float2Lanes gatherTwoActive(NativeSlot slot, U32 firstElements, Mask active)
{
    return {gatherActive(slot, firstElements, active),
            gatherComponent(slot, firstElements, 1, active)};
}

// Three consecutive elements per lane, each read as gatherActive reads it.
inline Float3Lanes gatherThreeActive(NativeSlot slot, U32 firstElements, Mask active)
{
    return {gatherActive(slot, firstElements, active),
            gatherComponent(slot, firstElements, 1, active),
            gatherComponent(slot, firstElements, 2, active)};
}

inline bool holdsFourAtEachLane(NativeSlot slot, U32 firstElements)
{
    constexpr auto largestOffset = Word {0x7fffffff};

    if (slot.count < 4)
        return false;

    auto lastFirst = lesser(slot.count - 4, largestOffset);
    return (firstElements <= U32::broadcast(lastFirst)).all();
}

// Four consecutive elements per lane, each component checked against the slot by
// itself. Inactive lanes hold unspecified values.
inline Float4Lanes gatherFourActive(NativeSlot slot, U32 firstElements, Mask active)
{
    if (holdsFourAtEachLane(slot, firstElements)) [[likely]]
    {
        std::int32_t offsets[laneCount];
        I32::store(offsets, firstElements.asSigned());
        auto fours = esimd::loadFours(floatsOf(slot), offsets);
        return {fours[0], fours[1], fours[2], fours[3]};
    }

    return {gatherActive(slot, firstElements, active),
            gatherComponent(slot, firstElements, 1, active),
            gatherComponent(slot, firstElements, 2, active),
            gatherComponent(slot, firstElements, 3, active)};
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

// Calls visit(word, lane), the word a pointer for NativeAtomics.h, for the element
// at each active lane in ascending order, leaving out those past the slot.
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
                              visit(words + indices[lane], lane);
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
                  [&](Word* word, int lane) { values[lane] = loadRelaxed(word); });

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
                  [&](Word* word, int lane) { storeRelaxed(word, stored[lane]); });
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
                  [&](Word* word, int lane)
                  { previous[lane] = operation(word, operands[lane]); });

    return fromBits<Vector>(U32::load(previous));
}

template <typename Vector>
Vector atomicAdd(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(slot, elements, values, active, fetchAdd);
}

template <typename Vector>
Vector atomicSub(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(slot, elements, values, active, fetchSub);
}

template <typename Vector>
Vector atomicAnd(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(slot, elements, values, active, fetchAnd);
}

template <typename Vector>
Vector atomicOr(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(slot, elements, values, active, fetchOr);
}

template <typename Vector>
Vector atomicXor(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(slot, elements, values, active, fetchXor);
}

template <typename Vector>
Vector atomicExchange(NativeSlot slot, U32 elements, Vector values, Mask active)
{
    return applyAtomic(slot, elements, values, active, exchange);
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

template <std::size_t componentCount>
void scatterComponents(NativeSlot slot,
                       U32 firstElements,
                       const std::array<F32, componentCount>& components,
                       Mask active)
{
    Word indices[laneCount];
    float values[componentCount][laneCount];
    U32::store(indices, firstElements);

    for (auto which = std::size_t {0}; which < componentCount; ++which)
        F32::store(values[which], components[which]);

    auto store = [&](int lane)
    {
        for (auto which = std::size_t {0}; which < componentCount; ++which)
        {
            auto element = indices[lane] + static_cast<Word>(which);

            if (element < slot.count)
                floatsOf(slot)[element] = values[which][lane];
        }
    };

    forEachActiveLane(active, store);
}

// Writes each active lane's components to consecutive elements, in the order and
// with the check scatterActive has for each.
inline void scatterVector(NativeSlot slot,
                          U32 firstElements,
                          const Float2Lanes& value,
                          Mask active)
{
    scatterComponents<2>(slot, firstElements, {value.x, value.y}, active);
}

inline void scatterVector(NativeSlot slot,
                          U32 firstElements,
                          const Float3Lanes& value,
                          Mask active)
{
    scatterComponents<3>(slot, firstElements, {value.x, value.y, value.z}, active);
}

inline void scatterVector(NativeSlot slot,
                          U32 firstElements,
                          const Float4Lanes& value,
                          Mask active)
{
    scatterComponents<4>(
        slot, firstElements, {value.x, value.y, value.z, value.w}, active);
}
} // namespace
} // namespace eacp::GPU::CpuCompute::Native

#undef EACP_INLINE_CALLS
