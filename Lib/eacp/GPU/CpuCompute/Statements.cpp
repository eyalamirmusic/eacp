#include "Interpreter.h"
#include "SimdMath.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace eacp::GPU::CpuCompute
{
namespace
{
Word* statementFrame(const Context& context, int depth, int which)
{
    return context.lanes(context.plan.maskFrame(1 + 2 * depth + which));
}

void evaluateStep(const Context& context, const Plan::Step& step)
{
    evaluateRange(context, step.scheduleBegin, step.scheduleEnd);
}

void assignRow(const Context& context,
               std::uint32_t row,
               const Word* value,
               const MaskFrame& frame)
{
    auto* out = context.lanes(row);

    if (!frame.hasAll())
        context.kernels.blend(out, value, frame.mask, context.computedLanes);
    else if (out != value)
        Lanes::copy(out, value, context.batchLanes);
}

// Visits the active lanes in ascending order.
template <typename Visit>
void forEachActiveLane(const Word* mask, int lanes, Visit visit)
{
    constexpr auto chunk = 64;
    auto active = std::array<int, chunk> {};

    for (auto first = 0; first < lanes; first += chunk)
    {
        auto end = first + chunk < lanes ? first + chunk : lanes;
        auto count = 0;

        for (auto lane = first; lane < end; ++lane)
        {
            active[static_cast<std::size_t>(count)] = lane;
            count += mask[lane] != 0 ? 1 : 0;
        }

        for (auto which = 0; which < count; ++which)
            visit(active[static_cast<std::size_t>(which)]);
    }
}

template <typename Visit>
void forEachActiveLane(const Context& context, const MaskFrame& frame, Visit visit)
{
    auto lanes = context.batchLanes;

    if (!frame.hasAll())
    {
        forEachActiveLane(frame.mask, lanes, visit);
        return;
    }

    for (auto lane = 0; lane < lanes; ++lane)
        visit(lane);
}

void assignElement(const Context& context,
                   const Plan::Step& step,
                   const Plan::Variable& variable,
                   const MaskFrame& frame)
{
    const auto& value = context.plan.node(step.value);
    const auto* indices = context.lanes(context.plan.node(step.index), 0);
    auto isSigned = step.type == ValueType::Int;
    auto last = variable.elements - 1;
    auto stride = context.stride;

    auto store = [&](int lane)
    {
        auto index = indices[lane];
        auto element =
            isSigned ? std::clamp(Lanes::toSigned(index), 0, last)
                     : static_cast<int>(std::min(index, static_cast<Word>(last)));

        for (auto component = 0; component < value.components; ++component)
        {
            auto row = element * variable.components + step.component + component;
            context.lanes(variable.storage)[row * stride + lane] =
                context.lanes(value, component)[lane];
        }
    };

    forEachActiveLane(context, frame, store);
}

void assignVariable(const Context& context,
                    const Plan::Step& step,
                    const MaskFrame& frame)
{
    evaluateStep(context, step);

    const auto& variable = context.plan.variables()[step.slot];
    const auto& value = context.plan.node(step.value);

    if (step.index >= 0)
    {
        assignElement(context, step, variable, frame);
        return;
    }

    for (auto element = 0; element < variable.elements; ++element)
        for (auto component = 0; component < value.components; ++component)
            assignRow(context,
                      variable.storage
                          + static_cast<std::uint32_t>((element * variable.components
                                                        + step.component + component)
                                                       * context.stride),
                      context.lanes(value, component),
                      frame);
}

bool isWholeRun(const Word* mask, int count)
{
    auto all = ~Word {0};

    for (auto lane = 0; lane < count; ++lane)
        all &= mask[lane];

    return all != 0;
}

bool isWholeRun(const Context& context, const MaskFrame& frame, const LaneRun& run)
{
    if (frame.hasAll())
        return true;

    auto count = run.end - run.begin;
    return count < context.batchLanes && isWholeRun(frame.mask + run.begin, count);
}

// A null mask stores every lane.
template <typename Store>
void forEachStoredLane(const Word* mask, int count, Store store)
{
    if (mask != nullptr)
    {
        forEachActiveLane(mask, count, store);
        return;
    }

    for (auto lane = 0; lane < count; ++lane)
        store(lane);
}

template <int FixedScale, typename Element>
void storeStrided(
    std::byte* first, const Element* value, const Word* mask, int count, Word scale)
{
    auto step = static_cast<std::size_t>(FixedScale > 0 ? FixedScale : scale)
                * sizeof(Element);

    auto storeLane = [&](int lane)
    {
        std::memcpy(first + static_cast<std::size_t>(lane) * step,
                    value + lane,
                    sizeof(Element));
    };

    forEachStoredLane(mask, count, storeLane);
}

template <typename Element>
void storeScaled(
    std::byte* first, const Element* value, const Word* mask, int count, Word scale)
{
    switch (scale)
    {
        case 1:
            storeStrided<1>(first, value, mask, count, scale);
            return;
        case 2:
            storeStrided<2>(first, value, mask, count, scale);
            return;
        case 3:
            storeStrided<3>(first, value, mask, count, scale);
            return;
        case 4:
            storeStrided<4>(first, value, mask, count, scale);
            return;
        default:
            storeStrided<0>(first, value, mask, count, scale);
            return;
    }
}

constexpr auto halfChunkLanes = 64;
using HalfChunk = std::array<std::uint16_t, halfChunkLanes>;

void storeHalvesScaled(
    std::byte* first, const Word* value, const Word* mask, int count, Word scale)
{
    auto halves = HalfChunk {};
    auto step = std::size_t {scale} * sizeof(std::uint16_t);

    for (auto begin = 0; begin < count; begin += halfChunkLanes)
    {
        auto lanes = std::min(halfChunkLanes, count - begin);
        narrowToHalves(halves.data(), value + begin, lanes);
        storeScaled(first + static_cast<std::size_t>(begin) * step,
                    halves.data(),
                    mask != nullptr ? mask + begin : nullptr,
                    lanes,
                    scale);
    }
}

void storeRun(const Context& context,
              const SlotView& view,
              const LaneRun& run,
              const Word* value,
              const MaskFrame& frame,
              Word scale)
{
    auto elementSize = view.half ? sizeof(std::uint16_t) : sizeof(Word);
    auto* first = view.data + elementSize * run.element;
    auto count = run.end - run.begin;
    const auto* mask =
        isWholeRun(context, frame, run) ? nullptr : frame.mask + run.begin;
    value += run.begin;

    if (view.half)
        storeHalvesScaled(first, value, mask, count, scale);
    else
        storeScaled(first, value, mask, count, scale);
}

// Never touches a masked-out lane's element: another thread may be writing it.
void storeRamp(const Context& context,
               const Plan::Step& step,
               const MaskFrame& frame,
               int width,
               Word scale)
{
    const auto& view = context.slots[static_cast<std::size_t>(step.slot)];
    const auto* indices = context.lanes(context.plan.node(step.index));
    const auto& value = context.plan.node(step.value);

    for (auto component = 0; component < width; ++component)
    {
        auto start = indices[0] + static_cast<Word>(component);
        auto runs = RampBounds(start, scale, context.batchLanes).inRange(view.count);

        for (auto which = 0; which < runs.count; ++which)
            storeRun(context,
                     view,
                     runs.runs[static_cast<std::size_t>(which)],
                     context.lanes(value, component),
                     frame,
                     scale);
    }
}

void storeAtomically(const Context& context,
                     const Plan::Step& step,
                     const MaskFrame& frame,
                     const SlotView& view)
{
    const auto* indices = context.lanes(context.plan.node(step.index));
    const auto* values = context.lanes(context.plan.node(step.value));

    auto store = [&](int lane)
    {
        if (indices[lane] < view.count)
            view.atomicStore(indices[lane], values[lane]);
    };

    forEachActiveLane(context, frame, store);
}

void storeStructFields(const Context& context,
                       const Plan::Step& step,
                       const MaskFrame& frame,
                       const SlotView& view)
{
    const auto* indices = context.lanes(context.plan.node(step.index));
    const auto& value = context.plan.node(step.value);

    auto store = [&](int lane)
    {
        auto element = indices[lane];

        if (element >= view.count)
            return;

        for (auto component = 0; component < value.components; ++component)
            view.storeStruct(element,
                             step.component + component,
                             context.lanes(value, component)[lane]);
    };

    forEachActiveLane(context, frame, store);
}

// Lanes in ascending order: the last one to name an element wins.
void storeScatteredHalves(const Context& context,
                          const Plan::Step& step,
                          const MaskFrame& frame,
                          const SlotView& view,
                          int width)
{
    const auto* indices = context.lanes(context.plan.node(step.index));
    const auto& value = context.plan.node(step.value);
    auto count = context.batchLanes;
    auto halves = std::array<HalfChunk, 4> {};

    for (auto begin = 0; begin < count; begin += halfChunkLanes)
    {
        auto lanes = std::min(halfChunkLanes, count - begin);

        for (auto component = 0; component < width; ++component)
            narrowToHalves(halves[static_cast<std::size_t>(component)].data(),
                           context.lanes(value, component) + begin,
                           lanes);

        auto store = [&](int lane)
        {
            for (auto component = 0; component < width; ++component)
            {
                const auto& row = halves[static_cast<std::size_t>(component)];
                auto element = indices[begin + lane] + static_cast<Word>(component);

                if (element < view.count)
                    std::memcpy(view.data + sizeof(std::uint16_t) * element,
                                row.data() + lane,
                                sizeof(std::uint16_t));
            }
        };

        forEachStoredLane(
            frame.hasAll() ? nullptr : frame.mask + begin, lanes, store);
    }
}

void storeElements(const Context& context,
                   const Plan::Step& step,
                   const MaskFrame& frame,
                   int width)
{
    evaluateStep(context, step);

    const auto& view = context.slots[static_cast<std::size_t>(step.slot)];

    if (view.count == 0)
        return;

    if (view.structStride > 0)
    {
        storeStructFields(context, step, frame, view);
        return;
    }

    if (width == 1 && context.plan.access(step.slot) == BufferAccess::Atomic)
    {
        storeAtomically(context, step, frame, view);
        return;
    }

    if (step.ramp)
    {
        storeRamp(context, step, frame, width, step.rampScale);
        return;
    }

    const auto* indices = context.lanes(context.plan.node(step.index));
    const auto& value = context.plan.node(step.value);

    if (width == 1 && isContiguousRow(indices, context.batchLanes))
    {
        storeRamp(context, step, frame, width, 1u);
        return;
    }

    if (view.half)
    {
        storeScatteredHalves(context, step, frame, view, width);
        return;
    }

    forEachActiveLane(
        context,
        frame,
        [&](int lane)
        {
            for (auto component = 0; component < width; ++component)
            {
                auto element = indices[lane] + static_cast<Word>(component);

                if (element < view.count)
                    view.store(element, context.lanes(value, component)[lane]);
            }
        });
}

void storeShared(const Context& context,
                 const Plan::Step& step,
                 const MaskFrame& frame)
{
    evaluateStep(context, step);

    const auto& shared = context.plan.sharedArrays()[step.slot];
    const auto* indices = context.lanes(context.plan.node(step.index));
    const auto& value = context.plan.node(step.value);
    auto* storage = context.lanes(shared.storage);
    auto elements = static_cast<Word>(shared.elements);
    auto components = shared.components;

    forEachActiveLane(
        context,
        frame,
        [&](int lane)
        {
            if (indices[lane] >= elements)
                return;

            auto* element = storage + indices[lane] * static_cast<Word>(components);

            for (auto component = 0; component < components; ++component)
                element[component] = context.lanes(value, component)[lane];
        });
}

AtomicOutcome applySharedAtomic(Word* element,
                                const Plan::Step& step,
                                Word value,
                                Word compare)
{
    auto old = *element;

    if (step.atomic == AtomicOperation::CompareExchange)
    {
        auto exchanged = old == compare;
        *element = exchanged ? value : old;
        return {old, exchanged};
    }

    *element = atomicCombine(step.atomic, step.type == ValueType::Int, old, value);
    return {old};
}

// Lanes in ascending order; an element out of range is left alone and yields 0.
void runAtomic(const Context& context,
               const Plan::Step& step,
               const MaskFrame& frame)
{
    evaluateStep(context, step);

    const auto& plan = context.plan;
    const auto* indices = context.lanes(plan.node(step.index));
    const auto* values = context.lanes(plan.node(step.value));
    const auto* compares =
        step.compare >= 0 ? context.lanes(plan.node(step.compare)) : values;
    auto* previous = context.lanes(plan.variables()[step.slot].storage);
    auto* exchanged = step.exchanged >= 0
                          ? context.lanes(plan.variables()[step.exchanged].storage)
                          : nullptr;
    auto isSigned = step.type == ValueType::Int;
    const auto* view = static_cast<const SlotView*>(nullptr);
    auto* sharedWords = static_cast<Word*>(nullptr);
    auto elements = Word {0};

    if (step.memory == MemorySpace::Buffer)
    {
        view = &context.slots[static_cast<std::size_t>(step.buffer)];
        elements = view->count;
    }
    else
    {
        const auto& shared = plan.sharedArrays()[step.buffer];
        sharedWords = context.lanes(shared.storage);
        elements = static_cast<Word>(shared.elements);
    }

    auto apply = [&](int lane)
    {
        auto element = indices[lane];
        auto outcome = AtomicOutcome {};

        if (element < elements)
            outcome =
                view != nullptr
                    ? view->atomicApply(element,
                                        step.atomic,
                                        isSigned,
                                        values[lane],
                                        compares[lane])
                    : applySharedAtomic(
                          sharedWords + element, step, values[lane], compares[lane]);

        previous[lane] = outcome.previous;

        if (exchanged != nullptr)
            exchanged[lane] = Lanes::maskOf(outcome.exchanged);
    };

    forEachActiveLane(context, frame, apply);
}

constexpr bool hasFixedFold(int count)
{
    return count == 64 || count == 32 || count == 16;
}

// A fold takes two lanes, or two rows as SimdMath::minimum does.
template <typename Fold>
void foldRows(Word* out, const Word* a, const Word* b, int count, Fold fold)
{
    if constexpr (std::is_invocable_v<Fold, Word, Word>)
        Lanes::zipWords(out, a, b, count, fold);
    else
        fold(out, a, b, count);
}

template <int count, typename Fold>
Word foldFixed(const Word* lanes, Fold fold)
{
    if constexpr (count == 1)
    {
        return lanes[0];
    }
    else
    {
        constexpr auto half = count / 2;
        auto folded = std::array<Word, half> {};

        foldRows(folded.data(), lanes, lanes + half, half, fold);

        return foldFixed<half>(folded.data(), fold);
    }
}

// The halving order defines a float sum's rounding. The scratch may be the lanes.
template <typename Fold>
Word foldHalving(const Word* lanes, Word* scratch, int count, Fold fold)
{
    if (!hasFixedFold(count) && lanes != scratch)
    {
        Lanes::copy(scratch, lanes, count);
        lanes = scratch;
    }

    while (count > 1 && !hasFixedFold(count))
    {
        auto half =
            static_cast<int>(std::bit_floor(static_cast<unsigned>(count - 1)));

        foldRows(scratch, scratch, scratch + half, count - half, fold);
        count = half;
    }

    switch (count)
    {
        case 64:
            return foldFixed<64>(lanes, fold);
        case 32:
            return foldFixed<32>(lanes, fold);
        case 16:
            return foldFixed<16>(lanes, fold);
        default:
            return lanes[0];
    }
}

Word reductionIdentity(GroupReduction reduction, ValueType type)
{
    auto isFloat = type == ValueType::Float;
    auto isSigned = type == ValueType::Int;

    switch (reduction)
    {
        case GroupReduction::Sum:
            return isFloat ? Lanes::toWord(-0.f) : 0u;
        case GroupReduction::Max:
            if (isFloat)
                return Lanes::toWord(-std::numeric_limits<float>::infinity());

            return isSigned ? Lanes::fromSigned(INT32_MIN) : 0u;
        case GroupReduction::Min:
            if (isFloat)
                return Lanes::toWord(std::numeric_limits<float>::infinity());

            return isSigned ? Lanes::fromSigned(INT32_MAX) : UINT32_MAX;
    }

    return 0u;
}

template <typename Run>
void withFold(const Plan::Step& step, Run run)
{
    using Lanes::fromSigned;
    using Lanes::toFloat;
    using Lanes::toSigned;
    using Lanes::toWord;

    if (step.type == ValueType::Float)
    {
        switch (step.reduction)
        {
            case GroupReduction::Sum:
                run([](Word a, Word b) { return toWord(toFloat(a) + toFloat(b)); });
                return;
            case GroupReduction::Max:
                run(SimdMath::maximum);
                return;
            case GroupReduction::Min:
                run(SimdMath::minimum);
                return;
        }
    }

    if (step.type == ValueType::Int && step.reduction != GroupReduction::Sum)
    {
        auto isMax = step.reduction == GroupReduction::Max;
        run(
            [isMax](Word a, Word b)
            {
                auto left = toSigned(a);
                auto right = toSigned(b);
                return fromSigned(isMax == (left > right) ? left : right);
            });
        return;
    }

    switch (step.reduction)
    {
        case GroupReduction::Sum:
            run([](Word a, Word b) { return a + b; });
            return;
        case GroupReduction::Max:
            run([](Word a, Word b) { return a > b ? a : b; });
            return;
        case GroupReduction::Min:
            run([](Word a, Word b) { return a < b ? a : b; });
            return;
    }
}

int reductionWidth(const Plan& plan, ReductionScope scope)
{
    auto lanes = plan.lanes();

    if (scope == ReductionScope::Group || lanes < simdGroupWidth)
        return lanes;

    return simdGroupWidth;
}

template <typename Fold>
void reduceMaskedBlock(Word* result,
                       const Word* value,
                       const Word* mask,
                       Word* scratch,
                       int count,
                       Word identity,
                       Fold fold)
{
    for (auto lane = 0; lane < count; ++lane)
        scratch[lane] = (value[lane] & mask[lane]) | (identity & ~mask[lane]);

    auto folded = foldHalving(scratch, scratch, count, fold);

    for (auto lane = 0; lane < count; ++lane)
        result[lane] = (folded & mask[lane]) | (result[lane] & ~mask[lane]);
}

void reduceGroup(const Context& context,
                 const Plan::Step& step,
                 const MaskFrame& frame)
{
    evaluateStep(context, step);

    const auto& plan = context.plan;
    const auto* value = context.lanes(plan.node(step.value));
    auto* scratch = context.lanes(plan.reductionScratch());
    auto* result = context.lanes(plan.variables()[step.slot].storage);
    auto identity = reductionIdentity(step.reduction, step.type);
    auto lanes = plan.lanes();
    auto width = reductionWidth(plan, step.scope);

    withFold(step,
             [&](auto fold)
             {
                 for (auto first = 0; first < lanes; first += width)
                 {
                     auto count = std::min(width, lanes - first);

                     if (frame.hasAll())
                         Lanes::fill(
                             result + first,
                             foldHalving(value + first, scratch, count, fold),
                             count);
                     else
                         reduceMaskedBlock(result + first,
                                           value + first,
                                           frame.mask + first,
                                           scratch,
                                           count,
                                           identity,
                                           fold);
                 }
             });
}

void clearFrame(const Context& context, MaskFrame& frame)
{
    if (frame.hasNone())
        return;

    Lanes::fill(frame.mask, 0u, context.computedLanes);
    frame.state = MaskState::None;
}

void copyFrame(const Context& context, MaskFrame& frame, const MaskFrame& from)
{
    if (!frame.hasAll() || !from.hasAll())
        Lanes::copy(frame.mask, from.mask, context.computedLanes);

    frame.state = from.state;
}

void removeLanes(const Context& context, MaskFrame& frame, const MaskFrame& leaving)
{
    if (frame.hasNone() || leaving.hasNone())
        return;

    if (leaving.hasAll())
    {
        clearFrame(context, frame);
        return;
    }

    auto* mask = frame.mask;
    const auto* cleared = leaving.mask;
    frame.state = buildMask(
        context, mask, [=](int lane) { return mask[lane] & ~cleared[lane]; });
}

void leaveLoop(const Context& context,
               MaskFrame& frame,
               const LoopFrame* loop,
               bool breaking)
{
    if (&frame != loop->iteration)
    {
        for (auto* outer = frame.parent; outer != nullptr; outer = outer->parent)
        {
            removeLanes(context, *outer, frame);

            if (outer == loop->iteration)
                break;
        }
    }

    if (breaking)
        removeLanes(context, *loop->live, frame);

    clearFrame(context, frame);
}

void splitFrame(const Context& context,
                const Word* condition,
                const MaskFrame& frame,
                MaskFrame& whenTrue,
                MaskFrame& whenFalse)
{
    auto lanes = context.batchLanes;
    auto padding = context.computedLanes - lanes;
    const auto* mask = frame.mask;
    auto* trueMask = whenTrue.mask;
    auto* falseMask = whenFalse.mask;
    auto trueSummary = MaskSummary {};
    auto falseSummary = MaskSummary {};

    for (auto lane = 0; lane < lanes; ++lane)
    {
        auto taken = mask[lane] & condition[lane];
        auto notTaken = mask[lane] & ~condition[lane];
        trueMask[lane] = taken;
        falseMask[lane] = notTaken;
        trueSummary.add(taken);
        falseSummary.add(notTaken);
    }

    Lanes::fill(trueMask + lanes, 0u, padding);
    Lanes::fill(falseMask + lanes, 0u, padding);
    whenTrue.state = trueSummary.state();
    whenFalse.state = falseSummary.state();
}

void intersectFrame(const Context& context,
                    const Word* condition,
                    const MaskFrame& frame,
                    MaskFrame& result)
{
    const auto* mask = frame.mask;
    result.state = buildMask(context,
                             result.mask,
                             [=](int lane) { return mask[lane] & condition[lane]; });
}

void runBranch(const Context& context,
               const Plan::Step& step,
               MaskFrame& frame,
               int depth,
               const LoopFrame* loop)
{
    evaluateStep(context, step);

    const auto* condition = context.lanes(context.plan.node(step.value));
    auto thenFrame = MaskFrame {statementFrame(context, depth, 0), &frame};
    auto elseFrame = MaskFrame {statementFrame(context, depth, 1), &frame};

    if (step.elseBody >= 0)
        splitFrame(context, condition, frame, thenFrame, elseFrame);
    else
        intersectFrame(context, condition, frame, thenFrame);

    if (!thenFrame.hasNone())
        runBlock(context, step.body, thenFrame, depth + 1, loop);

    if (!elseFrame.hasNone())
        runBlock(context, step.elseBody, elseFrame, depth + 1, loop);
}

void breakLoopIf(const Context& context,
                 const Plan::Step& step,
                 MaskFrame& frame,
                 int depth,
                 const LoopFrame* loop)
{
    evaluateStep(context, step);

    const auto* condition = context.lanes(context.plan.node(step.value));
    auto leaving = MaskFrame {statementFrame(context, depth, 0), &frame};
    intersectFrame(context, condition, frame, leaving);
    leaveLoop(context, leaving, loop, true);
}

// The lanes leave every frame up to the root and every loop around them.
void returnLanes(const Context& context, MaskFrame& frame, const LoopFrame* loop)
{
    for (auto* outer = frame.parent; outer != nullptr; outer = outer->parent)
        removeLanes(context, *outer, frame);

    for (auto* enclosing = loop; enclosing != nullptr; enclosing = enclosing->outer)
        removeLanes(context, *enclosing->live, frame);

    clearFrame(context, frame);
}

bool isLabelled(const Context& context, const Plan::Step& clause, Word selector)
{
    for (auto at = 0; at < clause.caseLabelCount; ++at)
        if (context.plan.caseLabel(clause.caseLabelBegin + at) == selector)
            return true;

    return false;
}

void findUnlabelled(const Context& context,
                    const Plan::Step& step,
                    const Word* selector,
                    const MaskFrame& frame,
                    Word* unlabelled)
{
    const auto& plan = context.plan;
    const auto& clauses = plan.block(step.body);

    for (auto lane = 0; lane < context.computedLanes; ++lane)
    {
        auto named = false;

        for (auto position = clauses.begin; position < clauses.end; ++position)
            named = named
                    || isLabelled(context,
                                  plan.step(plan.blockStep(position)),
                                  selector[lane]);

        unlabelled[lane] = frame.mask[lane] & Lanes::maskOf(!named);
    }
}

void runSwitch(const Context& context,
               const Plan::Step& step,
               MaskFrame& frame,
               int depth,
               const LoopFrame* loop)
{
    evaluateStep(context, step);

    const auto& plan = context.plan;
    const auto* selector = context.lanes(plan.node(step.value));
    auto* unlabelled = statementFrame(context, depth, 0);
    auto clauseFrame = MaskFrame {statementFrame(context, depth, 1), &frame};
    const auto& clauses = plan.block(step.body);

    if (step.isDefault)
        findUnlabelled(context, step, selector, frame, unlabelled);

    for (auto position = clauses.begin; position < clauses.end; ++position)
    {
        const auto& clause = plan.step(plan.blockStep(position));
        evaluateStep(context, clause);

        auto clauseLane = [&](int lane)
        {
            auto taken = isLabelled(context, clause, selector[lane]);
            auto byDefault = clause.isDefault ? unlabelled[lane] : Word {0};
            return frame.mask[lane] & (Lanes::maskOf(taken) | byDefault);
        };

        clauseFrame.state = buildMask(context, clauseFrame.mask, clauseLane);

        if (!clauseFrame.hasNone())
            runBlock(context, clause.body, clauseFrame, depth + 1, loop);
    }
}

// A return in the body ends its lanes for the body alone.
void runCall(const Context& context,
             const Plan::Step& step,
             const MaskFrame& frame,
             int depth)
{
    evaluateStep(context, step);

    auto body = MaskFrame {statementFrame(context, depth, 0), nullptr};
    copyFrame(context, body, frame);
    runBlock(context, step.body, body, depth + 1, nullptr);
}

void beginIteration(const Context& context,
                    const Word* condition,
                    MaskFrame& live,
                    MaskFrame& iteration)
{
    auto* liveMask = live.mask;
    auto* iterationMask = iteration.mask;

    auto advance = [=](int lane)
    {
        auto mask = liveMask[lane] & condition[lane];
        iterationMask[lane] = mask;
        return mask;
    };

    live.state = buildMask(context, liveMask, advance);
    iteration.state = live.state;
}

void runLoop(const Context& context,
             const Plan::Step& step,
             MaskFrame& frame,
             int depth,
             const LoopFrame* enclosing)
{
    auto live = MaskFrame {statementFrame(context, depth, 0), nullptr};
    auto iteration = MaskFrame {statementFrame(context, depth, 1), &frame};
    auto loop = LoopFrame {&iteration, &live, enclosing};
    const auto* condition = context.lanes(context.plan.node(step.value));

    copyFrame(context, live, frame);

    while (!live.hasNone())
    {
        evaluateStep(context, step);
        beginIteration(context, condition, live, iteration);

        if (live.hasNone())
            return;

        runBlock(context, step.body, iteration, depth + 1, &loop);

        if (step.continuing < 0 || live.hasNone())
            continue;

        copyFrame(context, iteration, live);
        runBlock(context, step.continuing, iteration, depth + 1, &loop);
    }
}
} // namespace

void runBlock(const Context& context,
              int block,
              MaskFrame& frame,
              int depth,
              const LoopFrame* loop)
{
    const auto& plan = context.plan;
    const auto& range = plan.block(block);

    for (auto position = range.begin; position < range.end; ++position)
    {
        const auto& step = plan.step(plan.blockStep(position));

        switch (step.kind)
        {
            case StatementKind::Declare:
            case StatementKind::Assign:
                assignVariable(context, step, frame);
                break;

            case StatementKind::If:
                runBranch(context, step, frame, depth, loop);

                if (step.bodiesJumpOut && frame.hasNone())
                    return;

                break;

            case StatementKind::Loop:
                runLoop(context, step, frame, depth, loop);

                if (step.bodiesJumpOut && frame.hasNone())
                    return;

                break;

            case StatementKind::Switch:
                runSwitch(context, step, frame, depth, loop);

                if (step.bodiesJumpOut && frame.hasNone())
                    return;

                break;

            case StatementKind::Break:
                leaveLoop(context, frame, loop, true);
                return;

            case StatementKind::Continue:
                leaveLoop(context, frame, loop, false);
                return;

            case StatementKind::BreakIf:
                breakLoopIf(context, step, frame, depth, loop);
                return;

            case StatementKind::Return:
                returnLanes(context, frame, loop);
                return;

            case StatementKind::Call:
                runCall(context, step, frame, depth);
                break;

            case StatementKind::Store:
                storeElements(context, step, frame, 1);
                break;

            case StatementKind::VectorStore:
                storeElements(
                    context, step, frame, plan.node(step.value).components);
                break;

            case StatementKind::SharedStore:
                storeShared(context, step, frame);
                break;

            case StatementKind::GroupReduce:
                reduceGroup(context, step, frame);
                break;

            case StatementKind::Atomic:
                runAtomic(context, step, frame);
                break;

            case StatementKind::SimdMatrixFill:
                fillSimdMatrix(context, step, frame);
                break;

            case StatementKind::SimdMatrixLoad:
                loadSimdMatrix(context, step, frame);
                break;

            case StatementKind::SimdMatrixStore:
                storeSimdMatrix(context, step, frame);
                break;

            case StatementKind::SimdMatrixMultiplyAdd:
                multiplyAddSimdMatrix(context, step, frame);
                break;

            case StatementKind::Barrier:
            default:
                break;
        }
    }
}
} // namespace eacp::GPU::CpuCompute
