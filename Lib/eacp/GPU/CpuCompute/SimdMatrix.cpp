#include "Helpers.h"
#include "Interpreter.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace eacp::GPU::CpuCompute
{
namespace
{
constexpr auto simdMatrixSide = static_cast<Word>(simdMatrixSize);

using SimdMatrixValues = std::array<float, Plan::fragmentElements>;

int simdMatrixFirstActiveLane(const Context& context,
                              const MaskFrame& frame,
                              int simdGroup)
{
    auto first = simdGroup * simdGroupWidth;
    auto end = std::min(first + simdGroupWidth, context.plan.lanes());

    for (auto lane = first; lane < end; ++lane)
        if (frame.mask[lane] != 0)
            return lane;

    return -1;
}

Word* simdMatrixFragment(const Context& context, int fragment, int simdGroup)
{
    return context.lanes(context.plan.fragment(fragment, simdGroup));
}

// Elements wrap modulo 2^32.
struct SimdMatrixPatch
{
    Word rowStart(Word row) const { return offset + row * stride; }

    Word offset = 0;
    Word stride = 0;
};

SimdMatrixPatch
    simdMatrixPatchOf(const Context& context, const Plan::Step& step, int lane)
{
    return {context.lanes(context.plan.node(step.index))[lane],
            context.lanes(context.plan.node(step.stride))[lane]};
}

// The float words a load or a store reaches: a buffer's or a shared array's.
struct SimdMatrixWords
{
    std::byte* at(Word word) const
    {
        return data + sizeof(Word) * std::size_t {word};
    }

    bool holdsRow(Word first) const
    {
        return std::uint64_t {first} + simdMatrixSide <= count;
    }

    Word load(Word word) const
    {
        auto value = Word {0};

        if (word < count)
            std::memcpy(&value, at(word), sizeof(Word));

        return value;
    }

    void store(Word word, Word value) const
    {
        if (word < count)
            std::memcpy(at(word), &value, sizeof(Word));
    }

    void loadRow(Word* row, Word first) const
    {
        if (holdsRow(first))
        {
            std::memcpy(row, at(first), rowBytes);
            return;
        }

        for (auto column = Word {0}; column < simdMatrixSide; ++column)
            row[column] = load(first + column);
    }

    void storeRow(const Word* row, Word first) const
    {
        if (holdsRow(first))
        {
            std::memcpy(at(first), row, rowBytes);
            return;
        }

        for (auto column = Word {0}; column < simdMatrixSide; ++column)
            store(first + column, row[column]);
    }

    static constexpr auto rowBytes = sizeof(Word) * simdMatrixSide;

    std::byte* data = nullptr;
    Word count = 0;
};

SimdMatrixWords simdMatrixWordsOf(const Context& context, const Plan::Step& step)
{
    if (step.memory == SimdMatrixMemory::Shared)
    {
        const auto& shared = context.plan.sharedArrays()[step.buffer];
        return {reinterpret_cast<std::byte*>(context.lanes(shared.storage)),
                static_cast<Word>(shared.elements)};
    }

    const auto& view = context.slots[static_cast<std::size_t>(step.buffer)];
    return {view.data, view.count};
}

// A packed element is the half of word element / 2 its parity picks.
template <typename Widen>
void simdMatrixLoadPacked(Word* fragment,
                          const SimdMatrixWords& words,
                          SimdMatrixPatch patch,
                          Widen widen)
{
    for (auto row = Word {0}; row < simdMatrixSide; ++row)
        for (auto column = Word {0}; column < simdMatrixSide; ++column)
        {
            auto element = patch.rowStart(row) + column;
            fragment[row * simdMatrixSide + column] =
                Lanes::toWord(widen(words.load(element / 2u), element % 2u));
        }
}

void simdMatrixLoad(Word* fragment,
                    const SimdMatrixWords& words,
                    SimdMatrixPatch patch,
                    SimdMatrixElement element)
{
    switch (element)
    {
        case SimdMatrixElement::Float:
            for (auto row = Word {0}; row < simdMatrixSide; ++row)
                words.loadRow(fragment + row * simdMatrixSide, patch.rowStart(row));
            return;
        case SimdMatrixElement::Half:
            simdMatrixLoadPacked(fragment,
                                 words,
                                 patch,
                                 [](Word word, Word parity)
                                 { return readHalf(word, parity); });
            return;
        case SimdMatrixElement::BFloat16:
            simdMatrixLoadPacked(fragment,
                                 words,
                                 patch,
                                 [](Word word, Word parity)
                                 { return readBFloat16(word, parity); });
            return;
    }
}

// Rows go in order, so where they overlap the last one wins.
void simdMatrixStore(const Word* fragment,
                     const SimdMatrixWords& words,
                     SimdMatrixPatch patch)
{
    for (auto row = Word {0}; row < simdMatrixSide; ++row)
        words.storeRow(fragment + row * simdMatrixSide, patch.rowStart(row));
}

template <typename Visit>
void simdMatrixForEachActiveGroup(const Context& context,
                                  const MaskFrame& frame,
                                  Visit visit)
{
    for (auto simdGroup = 0; simdGroup < context.plan.simdGroupCount(); ++simdGroup)
    {
        auto lane = simdMatrixFirstActiveLane(context, frame, simdGroup);

        if (lane >= 0)
            visit(simdGroup, lane);
    }
}

void simdMatrixMultiplyAdd(Word* accumulator, const Word* left, const Word* right)
{
    auto product = SimdMatrixValues {};

    for (auto row = 0; row < simdMatrixSize; ++row)
    {
        for (auto column = 0; column < simdMatrixSize; ++column)
        {
            auto at = row * simdMatrixSize + column;
            auto sum = Lanes::toFloat(accumulator[at]);

            for (auto k = 0; k < simdMatrixSize; ++k)
            {
                auto term = Lanes::toFloat(left[row * simdMatrixSize + k]);
                sum += term * Lanes::toFloat(right[k * simdMatrixSize + column]);
            }

            product[static_cast<std::size_t>(at)] = sum;
        }
    }

    for (auto at = 0; at < Plan::fragmentElements; ++at)
        accumulator[at] = Lanes::toWord(product[static_cast<std::size_t>(at)]);
}
} // namespace

void fillSimdMatrix(const Context& context,
                    const Plan::Step& step,
                    const MaskFrame& frame)
{
    evaluateRange(context, step.scheduleBegin, step.scheduleEnd);

    const auto* values = context.lanes(context.plan.node(step.value));

    simdMatrixForEachActiveGroup(
        context,
        frame,
        [&](int simdGroup, int lane)
        {
            Lanes::fill(simdMatrixFragment(context, step.slot, simdGroup),
                        values[lane],
                        Plan::fragmentElements);
        });
}

void loadSimdMatrix(const Context& context,
                    const Plan::Step& step,
                    const MaskFrame& frame)
{
    evaluateRange(context, step.scheduleBegin, step.scheduleEnd);

    auto words = simdMatrixWordsOf(context, step);

    simdMatrixForEachActiveGroup(
        context,
        frame,
        [&](int simdGroup, int lane)
        {
            simdMatrixLoad(simdMatrixFragment(context, step.slot, simdGroup),
                           words,
                           simdMatrixPatchOf(context, step, lane),
                           step.element);
        });
}

void storeSimdMatrix(const Context& context,
                     const Plan::Step& step,
                     const MaskFrame& frame)
{
    evaluateRange(context, step.scheduleBegin, step.scheduleEnd);

    auto words = simdMatrixWordsOf(context, step);

    simdMatrixForEachActiveGroup(
        context,
        frame,
        [&](int simdGroup, int lane)
        {
            simdMatrixStore(simdMatrixFragment(context, step.slot, simdGroup),
                            words,
                            simdMatrixPatchOf(context, step, lane));
        });
}

void multiplyAddSimdMatrix(const Context& context,
                           const Plan::Step& step,
                           const MaskFrame& frame)
{
    simdMatrixForEachActiveGroup(
        context,
        frame,
        [&](int simdGroup, int)
        {
            simdMatrixMultiplyAdd(
                simdMatrixFragment(context, step.slot, simdGroup),
                simdMatrixFragment(context, step.left, simdGroup),
                simdMatrixFragment(context, step.right, simdGroup));
        });
}
} // namespace eacp::GPU::CpuCompute
