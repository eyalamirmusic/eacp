#include "Interpreter.h"

#include <algorithm>
#include <climits>

namespace eacp::GPU::CpuCompute
{
namespace
{
using namespace Lanes;

void evaluateConstruct(const Context& context, const Plan::Node& node)
{
    auto written = 0;

    for (auto which = 0; which < node.argCount; ++which)
    {
        const auto& argument = context.argumentNode(node, which);

        for (auto component = 0; component < argument.components; ++component)
            copy(context.lanes(node, written++),
                 context.lanes(argument, component),
                 context.computedLanes);
    }
}

void evaluateSwizzle(const Context& context, const Plan::Node& node)
{
    const auto& source = context.argumentNode(node, 0);

    for (auto component = 0; component < node.components; ++component)
        copy(
            context.lanes(node, component),
            context.lanes(source, node.swizzle[static_cast<std::size_t>(component)]),
            context.computedLanes);
}

void evaluateSelect(const Context& context, const Plan::Node& node)
{
    const auto* condition = context.operand(node, 0, 0);

    for (auto component = 0; component < node.components; ++component)
        select(context.lanes(node, component),
               condition,
               context.operand(node, 1, component),
               context.operand(node, 2, component),
               context.computedLanes);
}

template <typename Function>
void evaluateMapWords(const Context& context,
                      const Plan::Node& node,
                      Function function)
{
    for (auto component = 0; component < node.components; ++component)
        mapWords(context.lanes(node, component),
                 context.operand(node, 0, component),
                 context.computedLanes,
                 function);
}

template <typename Function>
void evaluateMapFloats(const Context& context,
                       const Plan::Node& node,
                       Function function)
{
    for (auto component = 0; component < node.components; ++component)
        mapFloats(context.lanes(node, component),
                  context.operand(node, 0, component),
                  context.computedLanes,
                  function);
}

template <typename Function>
void evaluateZipFloats(const Context& context,
                       const Plan::Node& node,
                       Function function)
{
    for (auto component = 0; component < node.components; ++component)
        zipFloats(context.lanes(node, component),
                  context.operand(node, 0, component),
                  context.operand(node, 1, component),
                  context.computedLanes,
                  function);
}

template <typename Function>
void evaluateZipWords(const Context& context,
                      const Plan::Node& node,
                      Function function)
{
    for (auto component = 0; component < node.components; ++component)
        zipWords(context.lanes(node, component),
                 context.operand(node, 0, component),
                 context.operand(node, 1, component),
                 context.computedLanes,
                 function);
}

template <typename Function>
void evaluateZipSigned(const Context& context,
                       const Plan::Node& node,
                       Function function)
{
    for (auto component = 0; component < node.components; ++component)
        zipSigned(context.lanes(node, component),
                  context.operand(node, 0, component),
                  context.operand(node, 1, component),
                  context.computedLanes,
                  function);
}

template <typename Compare>
void evaluateRelation(const Context& context,
                      const Plan::Node& node,
                      Compare compare)
{
    for (auto component = 0; component < node.components; ++component)
        compare(context.lanes(node, component),
                context.operand(node, 0, component),
                context.operand(node, 1, component),
                context.computedLanes);
}

template <typename Relate>
void compareBy(const Context& context, const Plan::Node& node, Relate relate)
{
    evaluateRelation(context,
                     node,
                     [&](Word* out, const Word* a, const Word* b, int count)
                     { relate(out, a, b, count); });
}

void evaluateCompareFloats(const Context& context, const Plan::Node& node)
{
    auto run = [&](auto relation)
    {
        compareBy(context,
                  node,
                  [&](Word* out, const Word* a, const Word* b, int count)
                  { compareFloats(out, a, b, count, relation); });
    };

    switch ((Relation) node.sub)
    {
        case Relation::Less:
            run([](float a, float b) { return a < b; });
            return;
        case Relation::LessEqual:
            run([](float a, float b) { return a <= b; });
            return;
        case Relation::Greater:
            run([](float a, float b) { return a > b; });
            return;
        case Relation::GreaterEqual:
            run([](float a, float b) { return a >= b; });
            return;
        case Relation::Equal:
            run([](float a, float b) { return a == b; });
            return;
        case Relation::NotEqual:
            run([](float a, float b) { return a != b; });
            return;
    }
}

void evaluateCompareUnsigned(const Context& context, const Plan::Node& node)
{
    auto run = [&](auto relation)
    {
        compareBy(context,
                  node,
                  [&](Word* out, const Word* a, const Word* b, int count)
                  { compareWords(out, a, b, count, relation); });
    };

    switch ((Relation) node.sub)
    {
        case Relation::Less:
            run([](Word a, Word b) { return a < b; });
            return;
        case Relation::LessEqual:
            run([](Word a, Word b) { return a <= b; });
            return;
        case Relation::Greater:
            run([](Word a, Word b) { return a > b; });
            return;
        case Relation::GreaterEqual:
            run([](Word a, Word b) { return a >= b; });
            return;
        case Relation::Equal:
            run([](Word a, Word b) { return a == b; });
            return;
        case Relation::NotEqual:
            run([](Word a, Word b) { return a != b; });
            return;
    }
}

void evaluateCompareSigned(const Context& context, const Plan::Node& node)
{
    auto run = [&](auto relation)
    {
        compareBy(context,
                  node,
                  [&](Word* out, const Word* a, const Word* b, int count)
                  { compareSigned(out, a, b, count, relation); });
    };

    switch ((Relation) node.sub)
    {
        case Relation::Less:
            run([](std::int32_t a, std::int32_t b) { return a < b; });
            return;
        case Relation::LessEqual:
            run([](std::int32_t a, std::int32_t b) { return a <= b; });
            return;
        case Relation::Greater:
            run([](std::int32_t a, std::int32_t b) { return a > b; });
            return;
        case Relation::GreaterEqual:
            run([](std::int32_t a, std::int32_t b) { return a >= b; });
            return;
        case Relation::Equal:
            run([](std::int32_t a, std::int32_t b) { return a == b; });
            return;
        case Relation::NotEqual:
            run([](std::int32_t a, std::int32_t b) { return a != b; });
            return;
    }
}

std::int32_t divideSigned(std::int32_t a, std::int32_t b)
{
    if (b == 0)
        return 0;

    return a == INT_MIN && b == -1 ? INT_MIN : a / b;
}

std::int32_t remainderSigned(std::int32_t a, std::int32_t b)
{
    if (b == 0)
        return 0;

    return a == INT_MIN && b == -1 ? 0 : a % b;
}

// a / d through d's reciprocal in double, exact for every 32-bit a.
struct InvariantDivisor
{
    explicit InvariantDivisor(Word divisorToUse)
        : divisor(divisorToUse)
        , reciprocal(1.0 / static_cast<double>(divisorToUse))
    {
    }

    Word quotient(Word a, Word& remainder) const
    {
        auto estimate = static_cast<Word>(static_cast<double>(a) * reciprocal);
        auto rest = a - estimate * divisor;
        auto isShort = rest >= divisor;
        remainder = isShort ? rest - divisor : rest;
        return isShort ? estimate + 1u : estimate;
    }

    Word divisor;
    double reciprocal;
};

void evaluateInvariantDivision(const Context& context,
                               const Plan::Node& node,
                               bool wantsRemainder)
{
    auto count = context.computedLanes;
    auto divisor = context.operand(node, 1, 0)[0];

    for (auto component = 0; component < node.components; ++component)
    {
        auto* out = context.lanes(node, component);

        if (divisor == 0)
        {
            fill(out, 0u, count);
            continue;
        }

        const auto* a = context.operand(node, 0, component);
        auto division = InvariantDivisor(divisor);

        for (auto lane = 0; lane < count; ++lane)
        {
            auto remainder = Word {};
            auto quotient = division.quotient(a[lane], remainder);
            out[lane] = wantsRemainder ? remainder : quotient;
        }
    }
}

using OperandLanes = std::array<const Word*, 16>;

OperandLanes operandLanes(const Context& context,
                          const Plan::Node& node,
                          int which,
                          int count)
{
    auto lanes = OperandLanes {};

    for (auto component = 0; component < count; ++component)
        lanes[static_cast<std::size_t>(component)] =
            context.operand(node, which, component);

    return lanes;
}

// Element (column, row) is component column * rows + row.
void evaluateMatrixVector(const Context& context, const Plan::Node& node)
{
    auto columns = static_cast<int>(node.columns);
    auto rows = static_cast<int>(node.rows);
    auto matrix = operandLanes(context, node, 0, columns * rows);
    auto vector = operandLanes(context, node, 1, columns);
    auto count = context.computedLanes;

    for (auto row = 0; row < rows; ++row)
    {
        auto* out = context.lanes(node, row);

        for (auto column = 0; column < columns; ++column)
            accumulateProduct(
                out, matrix[column * rows + row], vector[column], column, count);
    }
}

void evaluateVectorMatrix(const Context& context, const Plan::Node& node)
{
    auto columns = static_cast<int>(node.columns);
    auto rows = static_cast<int>(node.rows);
    auto vector = operandLanes(context, node, 0, rows);
    auto matrix = operandLanes(context, node, 1, columns * rows);
    auto count = context.computedLanes;

    for (auto column = 0; column < columns; ++column)
    {
        auto* out = context.lanes(node, column);

        for (auto row = 0; row < rows; ++row)
            accumulateProduct(
                out, vector[row], matrix[column * rows + row], row, count);
    }
}

// (order x rows) * (columns x order).
void evaluateMatrixMatrix(const Context& context, const Plan::Node& node)
{
    auto inner = static_cast<int>(node.order);
    auto rows = static_cast<int>(node.rows);
    auto columns = static_cast<int>(node.columns);
    auto leftMatrix = operandLanes(context, node, 0, inner * rows);
    auto rightMatrix = operandLanes(context, node, 1, columns * inner);
    auto count = context.computedLanes;

    for (auto column = 0; column < columns; ++column)
    {
        for (auto row = 0; row < rows; ++row)
        {
            auto* out = context.lanes(node, column * rows + row);

            for (auto k = 0; k < inner; ++k)
                accumulateProduct(out,
                                  leftMatrix[k * rows + row],
                                  rightMatrix[column * inner + k],
                                  k,
                                  count);
        }
    }
}

int clampedLaneIndex(Word index, bool isSigned, int count)
{
    if (isSigned)
        return std::clamp(toSigned(index), 0, count - 1);

    return static_cast<int>(std::min(index, static_cast<Word>(count - 1)));
}

void evaluateMatrixColumn(const Context& context, const Plan::Node& node)
{
    auto columns = static_cast<int>(node.columns);
    auto rows = static_cast<int>(node.rows);
    auto matrix = operandLanes(context, node, 0, columns * rows);
    const auto* indices = context.operand(node, 1, 0);
    auto isSigned = node.sub != 0;
    auto count = context.computedLanes;

    for (auto lane = 0; lane < count; ++lane)
    {
        auto column = clampedLaneIndex(indices[lane], isSigned, columns);

        for (auto row = 0; row < rows; ++row)
            context.lanes(node, row)[lane] = matrix[column * rows + row][lane];
    }
}

void evaluateVariableElementRead(const Context& context, const Plan::Node& node)
{
    const auto& variable = context.plan.variables()[node.immediate];
    const auto* storage = context.lanes(variable.storage);
    const auto* indices = context.operand(node, 0, 0);
    auto isSigned = node.sub != 0;
    auto stride = context.stride;
    auto count = context.computedLanes;

    for (auto component = 0; component < node.components; ++component)
    {
        auto* out = context.lanes(node, component);

        for (auto lane = 0; lane < count; ++lane)
        {
            auto element =
                clampedLaneIndex(indices[lane], isSigned, variable.elements);
            auto row = element * variable.components + node.component + component;
            out[lane] = storage[row * stride + lane];
        }
    }
}

template <typename Element>
Word loadBits(const std::byte* at)
{
    auto bits = Element {};
    std::memcpy(&bits, at, sizeof(Element));
    return bits;
}

template <typename Element>
void readElements(
    Word* out, const Word* indices, Word offset, const SlotView& view, int count)
{
    auto size = view.count;

    if (size == 0)
    {
        Lanes::fill(out, 0u, count);
        return;
    }

    for (auto lane = 0; lane < count; ++lane)
    {
        auto element = indices[lane] + offset;
        auto inRange = element < size;
        auto readable = std::size_t {inRange ? element : 0u};
        auto bits = loadBits<Element>(view.data + sizeof(Element) * readable);
        out[lane] = inRange ? bits : 0u;
    }
}

template <typename Element, int FixedScale>
void copyStrided(Word* out, const std::byte* first, int count, Word scale)
{
    auto step = static_cast<std::size_t>(FixedScale > 0 ? FixedScale : scale)
                * sizeof(Element);

    for (auto lane = 0; lane < count; ++lane)
        out[lane] = loadBits<Element>(first + static_cast<std::size_t>(lane) * step);
}

template <typename Element>
void copyRun(Word* out, const SlotView& view, const LaneRun& run, Word scale)
{
    const auto* first = view.data + sizeof(Element) * run.element;
    auto count = run.end - run.begin;
    out += run.begin;

    switch (scale)
    {
        case 0:
            Lanes::fill(out, loadBits<Element>(first), count);
            return;
        case 1:
            copyStrided<Element, 1>(out, first, count, scale);
            return;
        case 2:
            copyStrided<Element, 2>(out, first, count, scale);
            return;
        case 3:
            copyStrided<Element, 3>(out, first, count, scale);
            return;
        case 4:
            copyStrided<Element, 4>(out, first, count, scale);
            return;
        default:
            copyStrided<Element, 0>(out, first, count, scale);
            return;
    }
}

template <typename Element>
void readRamp(Word* out, Word start, Word scale, const SlotView& view, int lanes)
{
    auto runs = RampBounds(start, scale, lanes).inRange(view.count);
    auto zeroFrom = 0;

    for (auto which = 0; which < runs.count; ++which)
    {
        const auto& run = runs.runs[static_cast<std::size_t>(which)];
        Lanes::fill(out + zeroFrom, 0u, run.begin - zeroFrom);
        copyRun<Element>(out, view, run, scale);
        zeroFrom = run.end;
    }

    Lanes::fill(out + zeroFrom, 0u, lanes - zeroFrom);
}

template <typename Element>
void readBuffer(const Context& context, const Plan::Node& node, const SlotView& view)
{
    const auto* indices = context.operand(node, 0, 0);
    auto lanes = context.batchLanes;
    auto isRamp = node.ramp || isContiguousRow(indices, lanes);
    auto scale = node.ramp ? node.rampScale : 1u;
    auto rampLanes = isRamp ? lanes : 0;
    auto padding = context.computedLanes - rampLanes;

    for (auto component = 0; component < node.components; ++component)
    {
        auto* out = context.lanes(node, component);
        auto offset = static_cast<Word>(component);

        if (isRamp)
            readRamp<Element>(out, indices[0] + offset, scale, view, rampLanes);

        readElements<Element>(
            out + rampLanes, indices + rampLanes, offset, view, padding);
    }
}

void evaluateBufferRead(const Context& context, const Plan::Node& node)
{
    const auto& view = context.slots[static_cast<std::size_t>(node.immediate)];

    if (!view.half)
    {
        readBuffer<Word>(context, node, view);
        return;
    }

    readBuffer<std::uint16_t>(context, node, view);

    for (auto component = 0; component < node.components; ++component)
        widenHalves(context.lanes(node, component), context.computedLanes);
}

void readHalfField(Word* out,
                   const Word* indices,
                   const SlotView& view,
                   const StructComponent& field,
                   int count)
{
    const auto* first = view.data + static_cast<std::size_t>(field.offset);

    for (auto lane = 0; lane < count; ++lane)
    {
        auto at = std::size_t {indices[lane]} * view.structStride;
        out[lane] =
            indices[lane] < view.count ? loadBits<std::uint16_t>(first + at) : 0u;
    }

    widenHalves(out, count);
}

// An element past the binding reads zero.
void evaluateStructRead(const Context& context, const Plan::Node& node)
{
    const auto& view = context.slots[static_cast<std::size_t>(node.immediate)];
    const auto* indices = context.operand(node, 0, 0);
    auto count = context.computedLanes;

    for (auto component = 0; component < node.components; ++component)
    {
        auto* out = context.lanes(node, component);
        auto which = node.component + component;
        const auto& field = view.components[which];

        if (field.half)
        {
            readHalfField(out, indices, view, field, count);
            continue;
        }

        for (auto lane = 0; lane < count; ++lane)
        {
            auto element = indices[lane];
            out[lane] = element < view.count ? view.loadStruct(element, which) : 0u;
        }
    }
}

void evaluateArrayRead(const Context& context, const Plan::Node& node)
{
    const auto& array = context.plan.arrays()[node.immediate];
    const auto* indices = context.operand(node, 0, 0);
    const auto* storage = context.lanes(array.storage);
    auto stride = context.stride;
    auto count = context.computedLanes;
    auto elements = array.elementCount;

    for (auto component = 0; component < node.components; ++component)
    {
        auto* out = context.lanes(node, component);

        for (auto lane = 0; lane < count; ++lane)
        {
            auto index = toSigned(indices[lane]);
            auto inRange = index >= 0 && index < elements;
            auto element = inRange ? index : 0;
            auto at = (element * array.components + component) * stride + lane;
            auto value = elements > 0 ? storage[at] : 0u;
            out[lane] = inRange ? value : 0u;
        }
    }
}

void evaluateSharedRead(const Context& context, const Plan::Node& node)
{
    const auto& shared = context.plan.sharedArrays()[node.immediate];
    const auto* indices = context.operand(node, 0, 0);
    const auto* storage = context.lanes(shared.storage);
    auto elements = static_cast<Word>(shared.elements);
    auto components = static_cast<Word>(shared.components);
    auto count = context.computedLanes;

    for (auto component = 0; component < node.components; ++component)
    {
        auto* out = context.lanes(node, component);

        if (elements == 0)
        {
            fill(out, 0u, count);
            continue;
        }

        for (auto lane = 0; lane < count; ++lane)
        {
            auto inRange = indices[lane] < elements;
            auto element = inRange ? indices[lane] : 0u;
            auto value =
                storage[element * components + static_cast<Word>(component)];
            out[lane] = inRange ? value : 0u;
        }
    }
}

void evaluateAtomicLoad(const Context& context, const Plan::Node& node)
{
    const auto& view = context.slots[static_cast<std::size_t>(node.immediate)];
    const auto* indices = context.operand(node, 0, 0);
    auto* out = context.lanes(node);
    auto count = context.computedLanes;

    for (auto lane = 0; lane < count; ++lane)
        out[lane] = indices[lane] < view.count ? view.atomicLoad(indices[lane]) : 0u;
}

void evaluateNode(const Context& context, const Plan::Node& node)
{
    switch (node.op)
    {
        case Op::Leaf:
            return;

        case Op::Construct:
            evaluateConstruct(context, node);
            return;

        case Op::Swizzle:
            evaluateSwizzle(context, node);
            return;

        case Op::Select:
            evaluateSelect(context, node);
            return;

        case Op::NegF:
            evaluateMapFloats(context, node, [](float a) { return -a; });
            return;

        case Op::NegI:
            evaluateMapWords(context, node, [](Word a) { return Word {0} - a; });
            return;

        case Op::BitNot:
            evaluateMapWords(context, node, [](Word a) { return ~a; });
            return;

        case Op::AddF:
            evaluateZipFloats(context, node, [](float a, float b) { return a + b; });
            return;

        case Op::SubF:
            evaluateZipFloats(context, node, [](float a, float b) { return a - b; });
            return;

        case Op::MulF:
            evaluateZipFloats(context, node, [](float a, float b) { return a * b; });
            return;

        case Op::DivF:
            evaluateZipFloats(context, node, [](float a, float b) { return a / b; });
            return;

        case Op::AddI:
            evaluateZipWords(context, node, [](Word a, Word b) { return a + b; });
            return;

        case Op::SubI:
            evaluateZipWords(context, node, [](Word a, Word b) { return a - b; });
            return;

        case Op::MulI:
            evaluateZipWords(context, node, [](Word a, Word b) { return a * b; });
            return;

        case Op::DivU:
            if (node.invariantDivisor)
                evaluateInvariantDivision(context, node, false);
            else
                evaluateZipWords(context,
                                 node,
                                 [](Word a, Word b) { return b != 0 ? a / b : 0u; });
            return;

        case Op::RemU:
            if (node.invariantDivisor)
                evaluateInvariantDivision(context, node, true);
            else
                evaluateZipWords(context,
                                 node,
                                 [](Word a, Word b) { return b != 0 ? a % b : 0u; });
            return;

        case Op::DivS:
            evaluateZipSigned(context, node, divideSigned);
            return;

        case Op::RemS:
            evaluateZipSigned(context, node, remainderSigned);
            return;

        case Op::And:
            evaluateZipWords(context, node, [](Word a, Word b) { return a & b; });
            return;

        case Op::Or:
            evaluateZipWords(context, node, [](Word a, Word b) { return a | b; });
            return;

        case Op::Xor:
            evaluateZipWords(context, node, [](Word a, Word b) { return a ^ b; });
            return;

        case Op::EqMask:
            evaluateZipWords(context, node, [](Word a, Word b) { return ~(a ^ b); });
            return;

        case Op::Shl:
            evaluateZipWords(
                context, node, [](Word a, Word b) { return a << (b & 31u); });
            return;

        case Op::ShrU:
            evaluateZipWords(
                context, node, [](Word a, Word b) { return a >> (b & 31u); });
            return;

        case Op::ShrS:
            evaluateZipWords(context,
                             node,
                             [](Word a, Word b)
                             { return fromSigned(toSigned(a) >> (b & 31u)); });
            return;

        case Op::CmpF:
            evaluateCompareFloats(context, node);
            return;

        case Op::CmpU:
            evaluateCompareUnsigned(context, node);
            return;

        case Op::CmpS:
            evaluateCompareSigned(context, node);
            return;

        case Op::MatVec:
            evaluateMatrixVector(context, node);
            return;

        case Op::VecMat:
            evaluateVectorMatrix(context, node);
            return;

        case Op::MatMat:
            evaluateMatrixMatrix(context, node);
            return;

        case Op::MatrixColumn:
            evaluateMatrixColumn(context, node);
            return;

        case Op::VariableElementRead:
            evaluateVariableElementRead(context, node);
            return;

        case Op::BufferRead:
        case Op::BufferVectorRead:
            evaluateBufferRead(context, node);
            return;

        case Op::StructRead:
            evaluateStructRead(context, node);
            return;

        case Op::ArrayRead:
            evaluateArrayRead(context, node);
            return;

        case Op::SharedRead:
            evaluateSharedRead(context, node);
            return;

        case Op::AtomicLoad:
            evaluateAtomicLoad(context, node);
            return;

        default:
            evaluateCall(context, node);
            return;
    }
}

void roundToHalf(const Context& context, const Plan::Node& node)
{
    for (auto component = 0; component < node.components; ++component)
        roundToHalves(context.lanes(node, component), context.computedLanes);
}
} // namespace

void evaluateRange(const Context& context, int begin, int end)
{
    const auto& schedule = context.plan.schedule();

    for (auto position = begin; position < end; ++position)
    {
        const auto& node = context.plan.node(schedule[position]);
        evaluateNode(context, node);

        if (node.roundsToHalf)
            roundToHalf(context, node);
    }
}
} // namespace eacp::GPU::CpuCompute
