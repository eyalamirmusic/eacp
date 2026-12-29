#include "CoverageKernels.h"

#include <eacp/Canvas/Hairline.h>

#include <algorithm>
#include <cmath>

namespace eacp::CanvasGPU
{
using namespace GPU;

namespace
{
// Coverage works on a grid of 2^-20 pixel within one pixel row, as
// eacp-canvas's Coverage.cpp does: pieces arrive in 1/4096 pixel. x on that
// grid takes up to 39 bits, so it is a 64-bit UInt2 (low word, high word, two's
// complement); y, relative to its row, fits an Int.
constexpr auto fineBits = 20;
constexpr auto subpixelScale = 4096;

// Per piece in scratch: x at the slab's bottom and top (64-bit each), and the
// piece's direction.
constexpr auto pieceWords = 5u;
constexpr auto directionWord = 4u;
constexpr auto runWords = 3u;

enum Phase
{
    initPhase = 0,
    endsPhase,
    pairsPhase,
    heapifyPhase,
    heapsortPhase,
    uniquePhase,
    slabPhase,
    filterPhase,
    addPhase,
    sortPhase,
    windPhase,
    flushPhase,
    finalPhase,
    donePhase,
    resolvePhase,
    overflowPhase
};

static_assert(donePhase == coverageDone);
static_assert(overflowPhase == coverageOverflow);

enum StateWord
{
    phaseWord = coveragePhaseWord,
    iWord,
    jWord,
    countWord,
    distinctWord,
    slabWord,
    activeWord,
    sortAtWord,
    sortPieceWord,
    windingWord,
    returnWord,
    runPieceWord,
    xaWord,
    yaWord = xaWord + 2,
    xbWord,
    ybWord = xbWord + 2,
    fromWord,
    toWord,
    signWord,
    writeWord,
    heapWord,
    siftWord,
    cumulativeWord,
    usedWord = coverageUsedWord,
    cursorWord
};

static_assert(cumulativeWord < usedWord && cursorWord < coverageStateWords);

} // namespace

CoveragePairs coveragePairs(const Canvas::RowPieces& rowPieces,
                            Vector<std::int32_t>& byLeft)
{
    struct Extent
    {
        std::int64_t left, right, bottom, top;
        std::int32_t piece;
    };

    auto extents = Vector<Extent> {};
    extents.reserve(rowPieces.size());

    for (const auto& p: rowPieces)
        extents.add({std::min(p.x0, p.x1),
                     std::max(p.x0, p.x1),
                     std::min(p.y0, p.y1),
                     std::max(p.y0, p.y1),
                     (std::int32_t) extents.size()});

    std::sort(extents.begin(),
              extents.end(),
              [](const Extent& a, const Extent& b) { return a.left < b.left; });

    auto pairs = CoveragePairs {};

    for (auto a = 0; a < extents.size(); ++a)
    {
        byLeft.add(extents[a].piece);

        for (auto b = a + 1;
             b < extents.size() && extents[b].left < extents[a].right;
             ++b)
        {
            ++pairs.tested;

            if (extents[a].left < extents[b].right
                && std::min(extents[a].top, extents[b].top)
                       > std::max(extents[a].bottom, extents[b].bottom))
                ++pairs.crossings;
        }
    }

    return pairs;
}

std::int64_t coverageScratchWords(int pieces, std::int64_t crossings, int columns)
{
    if (pieces == 0)
        return 0;

    auto n = (std::int64_t) pieces;
    return 2 * n + crossings + (1 + pieceWords + runWords) * n
           + 3 * ((std::int64_t) columns + 1);
}

CoverageSlabs coverageSlabs(const Canvas::RowPieces& rowPieces)
{
    struct End
    {
        std::int64_t y;
        int change;
    };

    auto ends = Vector<End> {};
    ends.reserve(2 * (int) rowPieces.size());
    auto slabs = CoverageSlabs {};

    for (const auto& p: rowPieces)
    {
        auto isFlat = p.y0 == p.y1;
        ends.add({std::min(p.y0, p.y1), isFlat ? 0 : 1});
        ends.add({std::max(p.y0, p.y1), isFlat ? 0 : -1});

        if (!isFlat)
            slabs.cuts -= 1;
    }

    std::sort(ends.begin(),
              ends.end(),
              [](const End& a, const End& b) { return a.y < b.y; });

    auto spanning = 0.0;

    for (auto i = 0; i < ends.size(); ++i)
    {
        spanning += ends[i].change;

        if (i + 1 == ends.size() || ends[i + 1].y == ends[i].y)
            continue;

        slabs.count += 1;
        slabs.deepest = std::max(slabs.deepest, spanning);
        slabs.spanning += spanning;
        slabs.spanningPairs += spanning * (spanning - 1) / 2;
    }

    slabs.cuts += slabs.spanning;
    return slabs;
}

double coverageWorkBound(int pieces,
                         const CoveragePairs& pairs,
                         const CoverageSlabs& slabs,
                         int columns)
{
    using namespace CoverageCost;

    auto n = (double) pieces;
    auto w = (double) columns;
    auto resolve = w + 1;

    if (pieces == 0)
        return 2 + resolve;

    auto crossings = (double) pairs.crossings;
    auto boundaries = 2 * n + crossings;
    auto heapDepth = std::floor(std::log2(boundaries)) + 2;

    auto init = n + w + 2;
    auto ends = n + 1;
    auto rejects = n + (double) (pairs.tested - pairs.crossings);
    auto pairSteps = rejects * pairRejectStep + crossings * pairStep + 1;
    auto heap = (boundaries / 2 + 1) * heapDepth + boundaries * heapDepth + 2;
    auto unique = boundaries + 1;

    auto deepest = slabs.deepest;
    auto spanning = slabs.spanning + crossings * deepest;
    auto cuts = slabs.cuts + crossings * deepest;
    auto sortMoves = slabs.spanningPairs + crossings * deepest * (deepest - 1) / 2;

    auto phaseChanges = 5 * (slabs.count + crossings) + 1;
    auto filter = spanning;
    auto add = n;
    auto sort = 2 * spanning + sortMoves;
    auto wind = spanning;
    auto runs = spanning;
    auto final = n + 1;
    auto divisions = 3 * cuts * division;

    return init + ends + pairSteps + heap + unique + phaseChanges + filter + add
           + sort + wind + runs + final + divisions + resolve + 16;
}

CoverageKernel::CoverageKernel()
{
    compile();
}

void CoverageKernel::define()
{
    auto thread = threadId();

    auto word = [&](unsigned value) { return unsignedInteger(value); };
    auto literal64 = [&](unsigned value) { return uint2(word(value), 0u); };
    auto zero = toInt(word(0u));

    auto negate64 = function<UInt2(UInt2)>(
        "negate64",
        [&](UInt2 v)
        {
            auto low = ~v.x() + 1u;
            return uint2(low, ~v.y() + select(low == 0u, 1u, 0u));
        });

    auto add64 = function<UInt2(UInt2, UInt2)>(
        "add64",
        [&](UInt2 a, UInt2 b)
        {
            auto low = a.x() + b.x();
            return uint2(low, a.y() + b.y() + select(low < a.x(), 1u, 0u));
        });

    auto subtract64 = function<UInt2(UInt2, UInt2)>(
        "subtract64",
        [&](UInt2 a, UInt2 b)
        {
            return uint2(a.x() - b.x(),
                         a.y() - b.y() - select(a.x() < b.x(), 1u, 0u));
        });

    auto isNegative = [](const UInt2& v) { return toInt(v.y()) < 0; };
    auto isZero = [](const UInt2& v) { return v.x() == 0u && v.y() == 0u; };

    auto lessSigned = [](const UInt2& a, const UInt2& b)
    { return toInt(a.y()) < toInt(b.y()) || (a.y() == b.y() && a.x() < b.x()); };

    auto lessUnsigned = [](const UInt2& a, const UInt2& b)
    { return a.y() < b.y() || (a.y() == b.y() && a.x() < b.x()); };

    auto abs64 = function<UInt2(UInt2)>(
        "abs64", [&](UInt2 v) { return select(toInt(v.y()) < 0, negate64(v), v); });

    // The exact product of two 32-bit magnitudes, from four 16 x 16-bit
    // partial products.
    auto multiply32 = function<UInt2(UInt, UInt)>(
        "multiply32",
        [&](UInt a, UInt b)
        {
            auto a0 = a & 0xffffu;
            auto a1 = a >> 16u;
            auto b0 = b & 0xffffu;
            auto b1 = b >> 16u;
            auto low = a0 * b0;
            auto cross0 = a1 * b0;
            auto cross1 = a0 * b1;
            auto middle = (low >> 16u) + (cross0 & 0xffffu) + (cross1 & 0xffffu);
            return uint2((low & 0xffffu) | (middle << 16u),
                         a1 * b1 + (cross0 >> 16u) + (cross1 >> 16u)
                             + (middle >> 16u));
        });

    auto multiply64 = function<UInt2(Int, Int)>(
        "multiply64",
        [&](Int a, Int b)
        {
            auto product = multiply32(toUInt(abs(a)), toUInt(abs(b)));
            return select((a < 0) != (b < 0), negate64(product), product);
        });

    // A 64-bit value times an Int, for products that fit 64 bits.
    auto multiplyWide = function<UInt2(UInt2, Int)>(
        "multiplyWide",
        [&](UInt2 a, Int b)
        {
            auto magnitude = var(abs64(a));
            auto factor = var(toUInt(abs(b)));
            auto low = var(multiply32(magnitude.get().x(), factor.get()));
            auto product = var(uint2(
                low.get().x(), low.get().y() + magnitude.get().y() * factor.get()));
            return select((toInt(a.y()) < 0) != (b < 0),
                          negate64(product.get()),
                          product.get());
        });

    auto shiftRight64 = function<UInt2(UInt2, UInt)>(
        "shiftRight64",
        [&](UInt2 v, UInt s)
        {
            auto carried = select(s == 0u, 0u, v.y() << ((32u - s) & 31u));
            return uint2((v.x() >> s) | carried, v.y() >> s);
        });

    auto shiftLeft64 = function<UInt2(UInt2, UInt)>(
        "shiftLeft64",
        [&](UInt2 v, UInt s)
        {
            auto carried = select(s == 0u, 0u, v.x() >> ((32u - s) & 31u));
            return uint2(v.x() << s, (v.y() << s) | carried);
        });

    // (quotient, remainder) of two 64-bit magnitudes, the divisor non-zero.
    // A divisor below 2^32: the high word divides natively, then restoring
    // division over the low word with the remainder's 33rd bit carried. A larger
    // one: the quotient fits 32 bits, found by restoring division from the top.
    auto divide64 = function<UInt4(UInt2, UInt2)>(
        "divide64",
        [&](UInt2 numerator, UInt2 divisor)
        {
            auto quotient = var(literal64(0u));
            auto remainder = var(literal64(0u));

            ifThen(
                divisor.y() == 0u,
                [&]
                {
                    auto d = var(divisor.x());
                    auto high = var(numerator.y() / d.get());
                    auto rest = var(numerator.y() % d.get());
                    auto low = var(0u);
                    auto bit = var(32u);

                    loop(bit.get() > 0u,
                         [&]
                         {
                             bit -= 1u;
                             auto carry = var(rest.get() >> 31u);
                             auto shifted =
                                 var((rest.get() << 1u)
                                     | ((numerator.x() >> bit.get()) & 1u));
                             auto take =
                                 var(carry.get() != 0u || shifted.get() >= d.get());
                             rest = select(
                                 take.get(), shifted.get() - d.get(), shifted.get());
                             low =
                                 low.get() | select(take.get(), 1u << bit.get(), 0u);
                         });

                    quotient = uint2(low.get(), high.get());
                    remainder = uint2(rest.get(), 0u);
                },
                [&]
                {
                    auto rest = var(numerator);
                    auto low = var(0u);
                    auto bit = var(32u);

                    loop(bit.get() > 0u,
                         [&]
                         {
                             bit -= 1u;
                             auto top = var(shiftRight64(rest.get(), bit.get()));

                             ifThen(!lessUnsigned(top.get(), divisor),
                                    [&]
                                    {
                                        rest = subtract64(
                                            rest.get(),
                                            shiftLeft64(divisor, bit.get()));
                                        low = low.get() | (1u << bit.get());
                                    });
                         });

                    quotient = uint2(low.get(), 0u);
                    remainder = rest.get();
                });

            return uint4(quotient.get().x(),
                         quotient.get().y(),
                         remainder.get().x(),
                         remainder.get().y());
        });

    // FixedPoint::roundDiv(numerator, divisor) with the divisor given as its
    // magnitude and whether it is negative.
    auto roundDivide = function<UInt2(UInt2, UInt2, UInt)>(
        "roundDivide",
        [&](UInt2 numerator, UInt2 divisor, UInt divisorIsNegative)
        {
            auto value =
                var(select(divisorIsNegative != 0u, negate64(numerator), numerator));
            auto negative = var(toInt(value.get().y()) < 0);
            auto parts = var(
                divide64(select(negative.get(), negate64(value.get()), value.get()),
                         divisor));
            auto quotient = var(uint2(parts.get().x(), parts.get().y()));
            auto remainder = var(uint2(parts.get().z(), parts.get().w()));

            ifThen(negative.get(),
                   [&]
                   {
                       ifThen(
                           !isZero(remainder.get()),
                           [&]
                           {
                               quotient = subtract64(negate64(quotient.get()),
                                                     literal64(1u));
                               remainder = subtract64(divisor, remainder.get());
                           },
                           [&] { quotient = negate64(quotient.get()); });
                   });

            auto up =
                !lessUnsigned(remainder.get(), subtract64(divisor, remainder.get()));
            return add64(quotient.get(), uint2(select(up, 1u, 0u), 0u));
        });

    // A piece's x ends on the fine grid (x0, x1 as 64-bit), and its y ends
    // relative to the bottom of its row.
    auto pieceXs = function<UInt4(UInt)>(
        "pieceXs",
        [&](UInt index)
        {
            auto p = pieces.read4(index);
            auto x0 = toUInt(p.x());
            auto x1 = toUInt(p.z());
            return uint4(x0 << 8u, x0 >> 24u, x1 << 8u, x1 >> 24u);
        });

    auto pieceYs = function<Int2(UInt, Int)>("pieceYs",
                                             [&](UInt index, Int rowBase)
                                             {
                                                 auto p = pieces.read4(index);
                                                 return int2((p.y() - rowBase) << 8,
                                                             (p.w() - rowBase) << 8);
                                             });

    auto xAt = function<UInt2(UInt4, Int2, Int)>(
        "xAt",
        [&](UInt4 xs, Int2 ys, Int y)
        {
            ifThen(y == ys.x(), [&] { returnEarly(uint2(xs.x(), xs.y())); });
            ifThen(y == ys.y(), [&] { returnEarly(uint2(xs.z(), xs.w())); });

            auto x0 = var(uint2(xs.x(), xs.y()));
            auto dx = var(subtract64(uint2(xs.z(), xs.w()), x0.get()));
            auto dy = ys.y() - ys.x();
            return add64(x0.get(),
                         roundDivide(multiplyWide(dx.get(), y - ys.x()),
                                     uint2(toUInt(abs(dy)), 0u),
                                     select(dy < 0, 1u, 0u)));
        });

    // The fuel of xAt's division, which a piece's own ends do without.
    auto divisionAt = [&](const Int2& ys, const Int& y)
    { return select(y == ys.x() || y == ys.y(), 0, (int) CoverageCost::division); };

    // Adds the part of a boundary within one column to cover and area: xs is
    // (xu, xv) as two 64-bit values, ys is (yu, yv).
    // The row's cover and area hold `columns` columns from `firstColumn` on;
    // every boundary lies at or right of firstColumn, and parts right of the
    // window are dropped as parts right of the bitmap are.
    auto addWithinColumn = function<void(UInt4, Int2, UInt, UInt, UInt, UInt)>(
        "addWithinColumn",
        [&](UInt4 xs,
            Int2 ys,
            UInt coverBase,
            UInt areaBase,
            UInt firstColumn,
            UInt columns)
        {
            auto xu = uint2(xs.x(), xs.y());
            auto xv = uint2(xs.z(), xs.w());
            auto dy = var(ys.y() - ys.x());
            ifThen(dy.get() == 0, [&] { returnEarly(); });

            auto lower = var(select(lessSigned(xv, xu), xv, xu));
            auto column = var(shiftRight64(lower.get(), unsignedInteger(fineBits)));

            ifThen(isNegative(lower.get())
                       || (column.get().y() == 0u && column.get().x() < firstColumn),
                   [&]
                   {
                       write(scratch, coverBase, scratch[coverBase] + dy.get());
                       returnEarly();
                   });

            ifThen(column.get().y() != 0u
                       || column.get().x() - firstColumn >= columns,
                   [&] { returnEarly(); });

            auto local = var(column.get().x() - firstColumn);
            auto at = var(coverBase + local.get());
            write(scratch, at.get(), scratch[at.get()] + dy.get());

            auto left = var(shiftLeft64(column.get(), unsignedInteger(fineBits)));
            auto u = toInt(subtract64(xu, left.get()).x());
            auto v = toInt(subtract64(xv, left.get()).x());
            auto areaAt = var(areaBase + 2u * local.get());
            auto added = var(multiply64(dy.get(), u + v));
            auto sum = var(add64(uint2(toUInt(scratch[areaAt.get()]),
                                       toUInt(scratch[areaAt.get() + 1u])),
                                 added.get()));
            write(scratch, areaAt.get(), toInt(sum.get().x()));
            write(scratch, areaAt.get() + 1u, toInt(sum.get().y()));
        });

    // The row this thread takes, and how far it may go.
    auto item = var(items.read2(thread));
    auto slot = var(item.get().x());
    auto grant = var(toInt(item.get().y()));
    auto fuel = var(grant.get());

    static_assert(coverageRowWords == 12);
    auto record = var(rows.read4(slot.get() * 3u));
    auto first = var(record.get().x());
    auto n = var(record.get().y());
    auto base = var(record.get().z());
    auto pixelRow = var(record.get().w());
    auto more = var(rows.read4(slot.get() * 3u + 1u));
    auto capacity = var(more.get().x());
    auto orderBase = var(more.get().y());
    auto firstColumn = var(more.get().z());
    auto columns = var(more.get().w());
    auto last = var(rows.read4(slot.get() * 3u + 2u));
    auto outRow = var(last.get().x());
    auto evenOdd = var(last.get().y());
    auto rowBase = var(toInt(pixelRow.get()) * subpixelScale);

    auto ysBase = var(base.get());
    auto activeBase = var(ysBase.get() + 2u * n.get() + capacity.get());
    auto pieceBase = var(activeBase.get() + n.get());
    auto runBase = var(pieceBase.get() + pieceWords * n.get());
    auto coverBase = var(runBase.get() + runWords * n.get());
    auto areaBase = var(coverBase.get() + columns.get() + 1u);

    // Record 0 for a piece the row does not have, which a phase the thread is
    // not in may still name.
    auto pieceRecord = [&](const Int& piece)
    { return select(toUInt(piece) < n.get(), first.get() + toUInt(piece), 0u); };

    auto stateAt = var(slot.get() * unsignedInteger(coverageStateWords));

    auto load = [&](int word)
    { return var(state[stateAt.get() + (unsigned) word]); };

    auto load64 = [&](int word)
    {
        return var(uint2(toUInt(state[stateAt.get() + (unsigned) word]),
                         toUInt(state[stateAt.get() + (unsigned) word + 1u])));
    };

    auto phase = load(phaseWord);
    auto i = load(iWord);
    auto j = load(jWord);
    auto count = load(countWord);
    auto distinct = load(distinctWord);
    auto slab = load(slabWord);
    auto active = load(activeWord);
    auto sortAt = load(sortAtWord);
    auto sortPiece = load(sortPieceWord);
    auto winding = load(windingWord);
    auto flushReturn = load(returnWord);
    auto runPiece = load(runPieceWord);
    auto xa = load64(xaWord);
    auto ya = load(yaWord);
    auto xb = load64(xbWord);
    auto yb = load(ybWord);
    auto pendingFrom = load(fromWord);
    auto pendingTo = load(toWord);
    auto pendingSign = load(signWord);
    auto pendingWrite = load(writeWord);
    auto heap = load(heapWord);
    auto sift = load(siftWord);
    auto cumulative = load(cumulativeWord);
    auto cursor = load(cursorWord);

    auto at = [](const auto& b, const Int& index)
    { return b.get() + toUInt(index); };

    auto ys = [&](const Int& index) { return scratch[at(ysBase, index)]; };
    auto setYs = [&](const Int& index, const Int& value)
    { write(scratch, at(ysBase, index), value); };

    auto activeAt = [&](const Int& index) { return scratch[at(activeBase, index)]; };

    auto pieceWord = [&](const Int& piece, unsigned word)
    { return pieceBase.get() + pieceWords * toUInt(piece) + word; };

    auto readX = [&](const Int& piece, unsigned word)
    {
        return uint2(toUInt(scratch[pieceWord(piece, word)]),
                     toUInt(scratch[pieceWord(piece, word) + 1u]));
    };

    auto writeX = [&](const Int& piece, unsigned word, const UInt2& value)
    {
        write(scratch, pieceWord(piece, word), toInt(value.x()));
        write(scratch, pieceWord(piece, word) + 1u, toInt(value.y()));
    };

    auto runWord = [&](const Int& piece, unsigned word)
    { return runBase.get() + runWords * toUInt(piece) + word; };

    auto isInside = [&](const Int& w)
    { return select(evenOdd.get() != 0u, (w & 1) != 0, w != 0); };

    // Whether piece a's crossing sorts before piece b's in the current slab:
    // by (x sum, x at the bottom, x at the top, direction, piece).
    auto sortsBefore = function<UInt(Int, Int, UInt)>(
        "sortsBefore",
        [&](Int a, Int b, UInt pieceStart)
        {
            auto wordOf = [&](const Int& piece, unsigned word)
            { return pieceStart + pieceWords * toUInt(piece) + word; };

            auto xOf = [&](const Int& piece, unsigned word)
            {
                return uint2(toUInt(scratch[wordOf(piece, word)]),
                             toUInt(scratch[wordOf(piece, word) + 1u]));
            };

            auto aBottom = var(xOf(a, 0u));
            auto aTop = var(xOf(a, 2u));
            auto bBottom = var(xOf(b, 0u));
            auto bTop = var(xOf(b, 2u));
            auto aSum = var(add64(aBottom.get(), aTop.get()));
            auto bSum = var(add64(bBottom.get(), bTop.get()));

            auto decide = [&](const Bool& before, const Bool& after)
            {
                ifThen(before, [&] { returnEarly(word(1u)); });
                ifThen(after, [&] { returnEarly(word(0u)); });
            };

            decide(lessSigned(aSum.get(), bSum.get()),
                   lessSigned(bSum.get(), aSum.get()));
            decide(lessSigned(aBottom.get(), bBottom.get()),
                   lessSigned(bBottom.get(), aBottom.get()));
            decide(lessSigned(aTop.get(), bTop.get()),
                   lessSigned(bTop.get(), aTop.get()));

            auto aDirection = scratch[wordOf(a, directionWord)];
            auto bDirection = scratch[wordOf(b, directionWord)];
            ifThen(aDirection != bDirection,
                   [&] { returnEarly(select(aDirection < bDirection, 1u, 0u)); });

            return select(a < b, 1u, 0u);
        });

    // Begins flushing the run of `piece` into cover and area as one boundary,
    // then going back to `returnTo`; adds the fuel of its divisions to `spent`.
    auto startFlush = [&](const Int& piece, int returnTo, Var<Int>& spent)
    {
        auto from = var(scratch[runWord(piece, 0u)]);
        auto to = var(scratch[runWord(piece, 1u)]);
        auto sign = var(scratch[runWord(piece, 2u)]);
        auto pxs = var(pieceXs(pieceRecord(piece)));
        auto pys = var(pieceYs(pieceRecord(piece), rowBase.get()));
        auto xFrom = var(xAt(pxs.get(), pys.get(), from.get()));
        auto xTo = var(xAt(pxs.get(), pys.get(), to.get()));
        spent += divisionAt(pys.get(), from.get());
        spent += divisionAt(pys.get(), to.get());

        ifThen(
            sign.get() > 0,
            [&]
            {
                xa = xFrom.get();
                ya = from.get();
                xb = xTo.get();
                yb = to.get();
            },
            [&]
            {
                xa = xTo.get();
                ya = to.get();
                xb = xFrom.get();
                yb = from.get();
            });

        runPiece = piece;
        flushReturn = returnTo;
        phase = (int) flushPhase;
    };

    loop(
        fuel.get() > 0 && phase.get() != (int) donePhase
            && phase.get() != (int) overflowPhase,
        [&]
        {
            auto current = var(phase.get());
            auto spent = var(0);

            auto stepIf = [&](const Bool& isDue, auto&& body)
            {
                ifThen(isDue,
                       [&]
                       {
                           spent += 1;
                           body();
                       });
            };

            auto when = [&](Phase p, auto&& body)
            { stepIf(current.get() == (int) p, body); };

            // Also in the iteration that reaches the phase from an earlier one.
            auto whenReached = [&](Phase p, auto&& body)
            { stepIf(phase.get() == (int) p, body); };

            when(initPhase,
                 [&]
                 {
                     ifThen(
                         n.get() == 0u,
                         [&]
                         {
                             phase = (int) resolvePhase;
                             i = 0;
                         },
                         [&]
                         {
                             ifThen(
                                 toUInt(i.get()) < n.get(),
                                 [&]
                                 {
                                     write(scratch, runWord(i.get(), 0u), 0);
                                     write(scratch, runWord(i.get(), 1u), 0);
                                     write(scratch, runWord(i.get(), 2u), 0);
                                     i += 1;
                                 },
                                 [&]
                                 {
                                     auto column = var(toUInt(i.get()) - n.get());

                                     ifThen(
                                         column.get() < columns.get() + 1u,
                                         [&]
                                         {
                                             write(scratch,
                                                   coverBase.get() + column.get(),
                                                   0);
                                             write(scratch,
                                                   areaBase.get()
                                                       + 2u * column.get(),
                                                   0);
                                             write(scratch,
                                                   areaBase.get() + 2u * column.get()
                                                       + 1u,
                                                   0);
                                             i += 1;
                                         },
                                         [&]
                                         {
                                             phase = (int) endsPhase;
                                             i = 0;
                                         });
                                 });
                         });
                 });

            when(endsPhase,
                 [&]
                 {
                     ifThen(
                         toUInt(i.get()) < n.get(),
                         [&]
                         {
                             auto pys =
                                 var(pieceYs(pieceRecord(i.get()), rowBase.get()));
                             setYs(i.get() * 2, pys.get().x());
                             setYs(i.get() * 2 + 1, pys.get().y());
                             write(scratch,
                                   pieceWord(i.get(), directionWord),
                                   select(pys.get().y() > pys.get().x(), 1, -1));
                             i += 1;
                         },
                         [&]
                         {
                             count = toInt(n.get()) * 2;
                             phase = (int) pairsPhase;
                             i = 0;
                             j = 1;
                         });
                 });

            // i and j count along the pieces sorted by their left end, so the first
            // j that starts at or right of i's right end is i's last.
            when(
                pairsPhase,
                [&]
                {
                    auto byLeftAt = [&](const Int& index)
                    { return orderBase.get() + n.get() + toUInt(index); };

                    auto nextPiece = [&]
                    {
                        i += 1;
                        j = i.get() + 1;
                    };

                    ifThen(
                        toUInt(i.get()) + 1u >= n.get(),
                        [&]
                        {
                            phase = (int) heapifyPhase;
                            heap = count.get();
                            sift = -1;
                            i = count.get() >> 1;
                        },
                        [&]
                        {
                            ifThen(
                                toUInt(j.get()) >= n.get(),
                                nextPiece,
                                [&]
                                {
                                    spent = (int) CoverageCost::pairRejectStep;
                                    auto ai =
                                        var(pieceRecord(pieces[byLeftAt(i.get())]));
                                    auto bi =
                                        var(pieceRecord(pieces[byLeftAt(j.get())]));
                                    auto ap = var(pieces.read4(ai.get()));
                                    auto bp = var(pieces.read4(bi.get()));
                                    auto a = ap.get();
                                    auto b = bp.get();
                                    auto startsWithin =
                                        var(min(b.x(), b.z()) < max(a.x(), a.z()));
                                    auto meets =
                                        startsWithin.get()
                                        && min(a.x(), a.z()) < max(b.x(), b.z())
                                        && min(max(a.y(), a.w()), max(b.y(), b.w()))
                                               > max(min(a.y(), a.w()),
                                                     min(b.y(), b.w()));

                                    ifThen(
                                        meets,
                                        [&]
                                        {
                                            spent = (int) CoverageCost::pairStep;
                                            auto axs = var(pieceXs(ai.get()));
                                            auto ays = var(
                                                pieceYs(ai.get(), rowBase.get()));
                                            auto bxs = var(pieceXs(bi.get()));
                                            auto bys = var(
                                                pieceYs(bi.get(), rowBase.get()));
                                            auto pa = ays.get();
                                            auto pb = bys.get();
                                            auto lo = var(max(min(pa.x(), pa.y()),
                                                              min(pb.x(), pb.y())));
                                            auto hi = var(min(max(pa.x(), pa.y()),
                                                              max(pb.x(), pb.y())));
                                            auto dLo = var(subtract64(
                                                xAt(axs.get(), ays.get(), lo.get()),
                                                xAt(bxs.get(),
                                                    bys.get(),
                                                    lo.get())));
                                            auto dHi = var(subtract64(
                                                xAt(axs.get(), ays.get(), hi.get()),
                                                xAt(bxs.get(),
                                                    bys.get(),
                                                    hi.get())));
                                            auto opposite =
                                                !isZero(dLo.get())
                                                && !isZero(dHi.get())
                                                && (isNegative(dLo.get())
                                                    != isNegative(dHi.get()));

                                            ifThen(
                                                opposite,
                                                [&]
                                                {
                                                    auto divisor = var(subtract64(
                                                        dLo.get(), dHi.get()));
                                                    auto offset = var(roundDivide(
                                                        multiplyWide(dLo.get(),
                                                                     hi.get()
                                                                         - lo.get()),
                                                        abs64(divisor.get()),
                                                        select(isNegative(
                                                                   divisor.get()),
                                                               1u,
                                                               0u)));
                                                    auto y = var(
                                                        lo.get()
                                                        + toInt(offset.get().x()));

                                                    ifThen(
                                                        lo.get() < y.get()
                                                            && y.get() < hi.get(),
                                                        [&]
                                                        {
                                                            ifThen(
                                                                toUInt(count.get())
                                                                    < 2u * n.get()
                                                                          + capacity
                                                                                .get(),
                                                                [&]
                                                                {
                                                                    setYs(
                                                                        count.get(),
                                                                        y.get());
                                                                    count += 1;
                                                                },
                                                                [&]
                                                                {
                                                                    phase = (int)
                                                                        overflowPhase;
                                                                });
                                                        });
                                                });
                                        });

                                    ifThen(
                                        startsWithin.get(),
                                        [&] { j += 1; },
                                        nextPiece);
                                });
                        });
                });

            // One step of sifting ys[sift] down a max-heap of `heap` values.
            auto siftStep = [&]
            {
                auto left = var(sift.get() * 2 + 1);

                ifThen(
                    left.get() >= heap.get(),
                    [&] { sift = -1; },
                    [&]
                    {
                        auto child = var(left.get());
                        auto right = left.get() + 1;
                        auto rightIndex = min(right, heap.get() - 1);

                        ifThen(right < heap.get() && ys(rightIndex) > ys(left.get()),
                               [&] { child = right; });

                        auto childValue = var(ys(child.get()));
                        auto value = var(ys(sift.get()));

                        ifThen(
                            childValue.get() > value.get(),
                            [&]
                            {
                                setYs(child.get(), value.get());
                                setYs(sift.get(), childValue.get());
                                sift = child.get();
                            },
                            [&] { sift = -1; });
                    });
            };

            when(heapifyPhase,
                 [&]
                 {
                     ifThen(sift.get() >= 0,
                            siftStep,
                            [&]
                            {
                                ifThen(
                                    i.get() > 0,
                                    [&]
                                    {
                                        i -= 1;
                                        sift = i.get();
                                    },
                                    [&] { phase = (int) heapsortPhase; });
                            });
                 });

            when(heapsortPhase,
                 [&]
                 {
                     ifThen(sift.get() >= 0,
                            siftStep,
                            [&]
                            {
                                ifThen(
                                    heap.get() > 1,
                                    [&]
                                    {
                                        auto top = var(ys(zero));
                                        setYs(zero, ys(heap.get() - 1));
                                        setYs(heap.get() - 1, top.get());
                                        heap -= 1;
                                        sift = 0;
                                    },
                                    [&]
                                    {
                                        phase = (int) uniquePhase;
                                        i = 0;
                                        distinct = 0;
                                    });
                            });
                 });

            when(uniquePhase,
                 [&]
                 {
                     ifThen(
                         i.get() < count.get(),
                         [&]
                         {
                             auto y = var(ys(i.get()));
                             auto last = max(distinct.get() - 1, 0);
                             auto isNew = distinct.get() == 0 || ys(last) != y.get();

                             ifThen(isNew,
                                    [&]
                                    {
                                        setYs(distinct.get(), y.get());
                                        distinct += 1;
                                    });

                             i += 1;
                         },
                         [&]
                         {
                             phase = (int) slabPhase;
                             slab = 1;
                             active = 0;
                             cursor = 0;
                         });
                 });

            whenReached(slabPhase,
                        [&]
                        {
                            ifThen(
                                slab.get() >= distinct.get(),
                                [&]
                                {
                                    phase = (int) finalPhase;
                                    i = 0;
                                },
                                [&]
                                {
                                    phase = (int) filterPhase;
                                    i = 0;
                                    j = 0;
                                });
                        });

            auto slabBottom = [&] { return ys(slab.get() - 1); };
            auto slabTop = [&] { return ys(slab.get()); };

            whenReached(
                filterPhase,
                [&]
                {
                    ifThen(
                        i.get() < active.get(),
                        [&]
                        {
                            auto piece = var(
                                max(min(activeAt(i.get()), toInt(n.get()) - 1), 0));
                            auto pys = var(
                                pieceYs(pieceRecord(piece.get()), rowBase.get()));
                            auto top = var(slabTop());
                            auto spans =
                                min(pys.get().x(), pys.get().y()) <= slabBottom()
                                && max(pys.get().x(), pys.get().y()) >= top.get();

                            ifThen(spans,
                                   [&]
                                   {
                                       spent += divisionAt(pys.get(), top.get());
                                       auto pxs =
                                           var(pieceXs(pieceRecord(piece.get())));
                                       writeX(
                                           piece.get(), 0u, readX(piece.get(), 2u));
                                       writeX(piece.get(),
                                              2u,
                                              xAt(pxs.get(), pys.get(), top.get()));
                                       write(scratch,
                                             at(activeBase, j.get()),
                                             piece.get());
                                       j += 1;
                                   });

                            i += 1;
                        },
                        [&]
                        {
                            active = j.get();
                            phase = (int) addPhase;
                            i = 0;
                        });
                });

            // Every lower end is a slab boundary, so a piece is reached once, in
            // the slab whose bottom is its lower end.
            whenReached(
                addPhase,
                [&]
                {
                    auto last = max(toInt(n.get()) - 1, 0);
                    auto orderAt =
                        var(select(n.get() > 0u,
                                   orderBase.get() + toUInt(min(cursor.get(), last)),
                                   0u));
                    auto piece = var(max(min(pieces[orderAt.get()], last), 0));
                    auto pys = var(pieceYs(pieceRecord(piece.get()), rowBase.get()));
                    auto bottom = var(slabBottom());
                    auto top = var(slabTop());

                    ifThen(
                        toUInt(cursor.get()) < n.get()
                            && min(pys.get().x(), pys.get().y()) <= bottom.get(),
                        [&]
                        {
                            auto spans =
                                max(pys.get().x(), pys.get().y()) >= top.get();

                            ifThen(spans,
                                   [&]
                                   {
                                       spent += divisionAt(pys.get(), top.get());
                                       auto pxs =
                                           var(pieceXs(pieceRecord(piece.get())));
                                       auto atLowerEnd = select(
                                           pys.get().x() < pys.get().y(),
                                           uint2(pxs.get().x(), pxs.get().y()),
                                           uint2(pxs.get().z(), pxs.get().w()));
                                       writeX(piece.get(), 0u, atLowerEnd);
                                       writeX(piece.get(),
                                              2u,
                                              xAt(pxs.get(), pys.get(), top.get()));
                                       write(scratch,
                                             at(activeBase, active.get()),
                                             piece.get());
                                       active += 1;
                                   });

                            cursor += 1;
                        },
                        [&]
                        {
                            phase = (int) sortPhase;
                            i = 1;
                            sortAt = -1;
                        });
                });

            // Insertion sort of the active pieces, kept in the last slab's order.
            whenReached(sortPhase,
                        [&]
                        {
                            ifThen(
                                sortAt.get() < 0,
                                [&]
                                {
                                    ifThen(
                                        i.get() < active.get(),
                                        [&]
                                        {
                                            sortPiece = activeAt(i.get());
                                            sortAt = i.get();
                                        },
                                        [&]
                                        {
                                            phase = (int) windPhase;
                                            i = 0;
                                            winding = 0;
                                        });
                                },
                                [&]
                                {
                                    auto previous =
                                        var(activeAt(max(sortAt.get() - 1, 0)));
                                    auto moves = sortAt.get() > 0
                                                 && sortsBefore(sortPiece.get(),
                                                                previous.get(),
                                                                pieceBase.get())
                                                        != 0u;

                                    ifThen(
                                        moves,
                                        [&]
                                        {
                                            write(scratch,
                                                  at(activeBase, sortAt.get()),
                                                  previous.get());
                                            sortAt -= 1;
                                        },
                                        [&]
                                        {
                                            write(scratch,
                                                  at(activeBase, sortAt.get()),
                                                  sortPiece.get());
                                            sortAt = -1;
                                            i += 1;
                                        });
                                });
                        });

            whenReached(
                windPhase,
                [&]
                {
                    ifThen(
                        i.get() < active.get(),
                        [&]
                        {
                            auto piece = var(activeAt(i.get()));
                            auto before = var(isInside(winding.get()));
                            winding +=
                                scratch[pieceWord(piece.get(), directionWord)];
                            auto after = var(isInside(winding.get()));

                            ifThen(
                                before.get() != after.get(),
                                [&]
                                {
                                    auto sign = var(select(after.get(), 1, -1));
                                    auto bottom = var(slabBottom());
                                    auto top = var(slabTop());
                                    auto runSign =
                                        var(scratch[runWord(piece.get(), 2u)]);
                                    auto extends =
                                        runSign.get() == sign.get()
                                        && scratch[runWord(piece.get(), 1u)]
                                               == bottom.get();

                                    ifThen(
                                        extends,
                                        [&]
                                        {
                                            write(scratch,
                                                  runWord(piece.get(), 1u),
                                                  top.get());
                                            i += 1;
                                        },
                                        [&]
                                        {
                                            pendingFrom = bottom.get();
                                            pendingTo = top.get();
                                            pendingSign = sign.get();
                                            pendingWrite = 1;

                                            ifThen(
                                                runSign.get() != 0,
                                                [&]
                                                {
                                                    startFlush(piece.get(),
                                                               windPhase,
                                                               spent);
                                                },
                                                [&]
                                                {
                                                    write(scratch,
                                                          runWord(piece.get(), 0u),
                                                          bottom.get());
                                                    write(scratch,
                                                          runWord(piece.get(), 1u),
                                                          top.get());
                                                    write(scratch,
                                                          runWord(piece.get(), 2u),
                                                          sign.get());
                                                    i += 1;
                                                });
                                        });
                                },
                                [&] { i += 1; });
                        },
                        [&]
                        {
                            slab += 1;
                            phase = (int) slabPhase;
                        });
                });

            whenReached(finalPhase,
                        [&]
                        {
                            ifThen(
                                toUInt(i.get()) < n.get(),
                                [&]
                                {
                                    ifThen(
                                        scratch[runWord(i.get(), 2u)] != 0,
                                        [&]
                                        {
                                            pendingWrite = 0;
                                            startFlush(i.get(), finalPhase, spent);
                                        },
                                        [&] { i += 1; });
                                },
                                [&]
                                {
                                    phase = (int) resolvePhase;
                                    i = 0;
                                    cumulative = 0;
                                });
                        });

            whenReached(flushPhase,
                        [&]
                        {
                            addWithinColumn(uint4(xa.get().x(),
                                                  xa.get().y(),
                                                  xb.get().x(),
                                                  xb.get().y()),
                                            int2(ya.get(), yb.get()),
                                            coverBase.get(),
                                            areaBase.get(),
                                            firstColumn.get(),
                                            columns.get());

                            auto keep = pendingWrite.get() != 0;
                            write(scratch,
                                  runWord(runPiece.get(), 0u),
                                  select(keep, pendingFrom.get(), 0));
                            write(scratch,
                                  runWord(runPiece.get(), 1u),
                                  select(keep, pendingTo.get(), 0));
                            write(scratch,
                                  runWord(runPiece.get(), 2u),
                                  select(keep, pendingSign.get(), 0));
                            i += 1;
                            phase = flushReturn.get();
                        });

            // min(floor(doubled area * 256 / 2), 255): the doubled area in units
            // of 2^-40 pixel, shifted right by 33.
            whenReached(
                resolvePhase,
                [&]
                {
                    ifThen(
                        toUInt(i.get()) < columns.get(),
                        [&]
                        {
                            auto column = toUInt(i.get());

                            ifThen(
                                n.get() == 0u,
                                [&] { write(coverage, outRow.get() + column, 0u); },
                                [&]
                                {
                                    cumulative += scratch[coverBase.get() + column];
                                    auto c = cumulative.get();
                                    auto covered =
                                        uint2(toUInt(c) << 21u, toUInt(c >> 11));
                                    auto area = uint2(
                                        toUInt(
                                            scratch[areaBase.get() + 2u * column]),
                                        toUInt(scratch[areaBase.get() + 2u * column
                                                       + 1u]));
                                    auto doubled = var(subtract64(covered, area));
                                    auto value = min(
                                        max(toInt(doubled.get().y()) >> 1, 0), 255);
                                    write(coverage,
                                          outRow.get() + column,
                                          toUInt(value));
                                });

                            i += 1;
                        },
                        [&] { phase = (int) donePhase; });
                });

            fuel -= spent.get();
        });

    auto store = [&](int word, const Int& value)
    { write(state, stateAt.get() + (unsigned) word, value); };

    auto store64 = [&](int word, const UInt2& value)
    {
        store(word, toInt(value.x()));
        store(word + 1, toInt(value.y()));
    };

    store(phaseWord, phase.get());
    store(cursorWord, cursor.get());
    store(iWord, i.get());
    store(jWord, j.get());
    store(countWord, count.get());
    store(distinctWord, distinct.get());
    store(slabWord, slab.get());
    store(activeWord, active.get());
    store(sortAtWord, sortAt.get());
    store(sortPieceWord, sortPiece.get());
    store(windingWord, winding.get());
    store(returnWord, flushReturn.get());
    store(runPieceWord, runPiece.get());
    store64(xaWord, xa.get());
    store(yaWord, ya.get());
    store64(xbWord, xb.get());
    store(ybWord, yb.get());
    store(fromWord, pendingFrom.get());
    store(toWord, pendingTo.get());
    store(signWord, pendingSign.get());
    store(writeWord, pendingWrite.get());
    store(heapWord, heap.get());
    store(siftWord, sift.get());
    store(cumulativeWord, cumulative.get());
    store(usedWord, grant.get() - fuel.get());
}

HairlineKernel::HairlineKernel()
{
    compile();
}

void HairlineKernel::define()
{
    using namespace HairlineWord;

    constexpr auto one = Canvas::hairlineOne;
    constexpr auto half = Canvas::hairlinePositionBits / 2;
    constexpr auto halfMask = (1 << half) - 1;
    constexpr auto toCoverage = Canvas::hairlinePositionBits - 8;

    auto integer = [&](int value)
    { return toInt(unsignedInteger((unsigned) value)); };

    // Canvas's cornerArea: floor((run * run + slope) / (2 * slope)) in words.
    auto cornerArea = function<UInt(UInt, UInt)>(
        "hairlineCornerArea",
        [&](UInt run, UInt slopeToUse)
        {
            auto high = var(run >> 12u);
            auto low = var(run & 0xFFFu);
            auto highPart = var(high.get() * high.get());
            auto middle = var(2u * high.get() * low.get());
            auto lowPart = var(low.get() * low.get() + slopeToUse);
            auto lowWord = var(lowPart.get() + ((middle.get() & 0xFFFFFu) << 12u));
            auto carry = var(select(lowWord.get() < lowPart.get(), 1u, 0u));
            auto withHigh = var(lowWord.get() + ((highPart.get() & 0xFFu) << 24u));
            carry += select(withHigh.get() < lowWord.get(), 1u, 0u);
            lowWord = withHigh.get();
            auto highWord =
                var((middle.get() >> 20u) + (highPart.get() >> 8u) + carry.get());
            auto divisor = var(2u * slopeToUse);
            auto quotient = var(highWord.get() / divisor.get());
            auto rest = var(highWord.get() % divisor.get());

            for (auto shift: {28u, 21u, 14u, 7u, 0u})
            {
                auto bits = shift == 28u ? 4u : 7u;
                auto next = var((rest.get() << bits)
                                | ((lowWord.get() >> shift) & ((1u << bits) - 1u)));
                quotient = (quotient.get() << bits) + next.get() / divisor.get();
                rest = next.get() % divisor.get();
            }

            return quotient.get();
        });

    auto areaBelow = [&](const Int& offset, const Int& slopeToUse)
    {
        auto low = var(offset - (slopeToUse >> 1));
        auto high = var(low.get() + slopeToUse);
        auto area = var(offset);

        ifThen(
            high.get() <= 0,
            [&] { area = integer(0); },
            [&]
            {
                ifThen(
                    low.get() >= one,
                    [&] { area = integer(one); },
                    [&]
                    {
                        ifThen(
                            low.get() < 0,
                            [&]
                            {
                                area = toInt(cornerArea(toUInt(high.get()),
                                                        toUInt(slopeToUse)));
                            },
                            [&]
                            {
                                ifThen(high.get() > one,
                                       [&]
                                       {
                                           area = one
                                                  - toInt(cornerArea(
                                                      toUInt(one - low.get()),
                                                      toUInt(slopeToUse)));
                                       });
                            });
                    });
            });

        return area.get();
    };

    auto item = var(threadId() + firstItem);

    ifThen(
        item.get() < itemEnd,
        [&]
        {
            auto low = var(0u);
            auto high = var(recordCount - 1u);

            loop(low.get() < high.get(),
                 [&]
                 {
                     auto middle = var((low.get() + high.get() + 1u) >> 1u);
                     ifThen(
                         hairline[prefixBase + middle.get()] <= item.get(),
                         [&] { low = middle.get(); },
                         [&] { high = middle.get() - 1u; });
                 });

            auto record =
                var(recordBase + low.get() * unsignedInteger(hairlineRecordWords));
            auto k = var(toInt(item.get() - hairline[prefixBase + low.get()]));
            auto field = [&](int word)
            { return hairline[record.get() + (unsigned) word]; };
            auto signedField = [&](int word) { return toInt(field(word)); };
            auto unpack = [&](const UInt& base, const UInt& index)
            {
                return (hairline[base + (index >> 1u)] >> ((index & 1u) * 16u))
                       & 0xFFFFu;
            };
            auto width = var(toInt(canvasWidth));
            auto height = var(toInt(canvasHeight));

            // Accumulator::add, into the window's words.
            auto add =
                [&](const Int& x, const Int& y, const UInt& value, const Bool& whole)
            {
                auto px = var(x);
                auto py = var(y);
                auto sx = var(toUInt(px.get()) - sumsLeft);
                auto sy = var(toUInt(height.get() - 1 - py.get()) - sumsTop);

                ifThen(value != 0u && px.get() >= 0 && py.get() >= 0
                           && px.get() < width.get() && py.get() < height.get()
                           && sx.get() < sumsWidth && sy.get() < sumsRows,
                       [&]
                       {
                           auto at = var(sumsBase
                                         + (sy.get() * sumsWidth + sx.get())
                                               * unsignedInteger(hairlineSumWords));
                           ifThen(
                               whole,
                               [&]
                               {
                                   atomicMax(sums, at.get(), value);
                                   atomicAdd(sums, at.get() + 1u, value);
                               },
                               [&] { atomicAdd(sums, at.get() + 2u, value); });
                       });
            };

            ifThen(
                field(kind) == segmentKind,
                [&]
                {
                    auto column = var(signedField(itemFirst) + k.get());
                    auto step = var(column.get() - signedField(first));

                    // hairlineCentre in 32 bits, each factor and the centre in
                    // 12-bit halves: within range for a step below 2^19 and a
                    // centre of 0 to 2^24.
                    auto stepFraction_ = var(signedField(stepFraction));
                    auto stepWhole_ = var(signedField(stepWhole));
                    auto centre_ = var(signedField(centre));
                    auto fractionPart = var(
                        (step.get() * (stepFraction_.get() >> half)
                         + ((step.get() * (stepFraction_.get() & halfMask)) >> half))
                        >> half);
                    auto rest = var((centre_.get() & halfMask)
                                    + step.get() * (stepWhole_.get() & halfMask)
                                    + fractionPart.get());
                    auto scaled = var((centre_.get() >> half)
                                      + step.get() * (stepWhole_.get() >> half)
                                      + (rest.get() >> half));
                    auto centreRow =
                        var(signedField(origin) + (scaled.get() >> half));
                    auto fraction = var(((scaled.get() & halfMask) << half)
                                        | (rest.get() & halfMask));

                    auto halfThickness_ = var(signedField(halfThickness));
                    auto slope_ = var(signedField(slope));
                    auto isLevel = var(field(level) != 0u);
                    auto lowest = var((fraction.get() - 2 * halfThickness_.get())
                                      >> Canvas::hairlinePositionBits);
                    auto highest =
                        var((fraction.get() + 2 * halfThickness_.get() + (one - 1))
                            >> Canvas::hairlinePositionBits);
                    auto isStart = var(column.get() == signedField(startColumn));
                    auto atEnd =
                        var(isStart.get() || column.get() == signedField(endColumn));
                    auto endFirstRow = var(select(
                        isStart.get(), signedField(startRow), signedField(endRow)));
                    auto endBase = var(record.get()
                                       + select(isStart.get(),
                                                unsignedInteger(startValues),
                                                unsignedInteger(endValues)));
                    auto isYMajor = var(field(yMajor) != 0u);
                    auto minorSize =
                        var(select(isYMajor.get(), width.get(), height.get()));

                    // hairlineProfile.
                    auto profile = [&](const Int& row)
                    {
                        auto value = var(integer(0));
                        auto rowStart = var(row * one);

                        ifThen(
                            isLevel.get(),
                            [&]
                            {
                                auto upper = var(fraction.get() + one / 2);
                                auto upperRow = var(((upper.get() + (one - 1))
                                                     >> Canvas::hairlinePositionBits)
                                                    - 1);
                                auto upperArea =
                                    var(upper.get() - upperRow.get() * one);
                                auto upperValue =
                                    var(select(upperArea.get() >= one,
                                               integer(256),
                                               (upperArea.get() >> toCoverage) + 1));
                                value = select(row == upperRow.get(),
                                               upperValue.get(),
                                               select(row == upperRow.get() - 1,
                                                      256 - upperValue.get(),
                                                      integer(0)));
                            },
                            [&]
                            {
                                auto upper =
                                    var(fraction.get() + halfThickness_.get()
                                        - rowStart.get());
                                auto lower =
                                    var(fraction.get() - halfThickness_.get()
                                        - rowStart.get());

                                ifThen(
                                    slope_.get() == 0,
                                    [&]
                                    {
                                        auto clampedUpper =
                                            min(max(upper.get(), integer(0)),
                                                integer(one));
                                        auto clampedLower =
                                            min(max(lower.get(), integer(0)),
                                                integer(one));
                                        value = (clampedUpper - clampedLower)
                                                >> toCoverage;
                                    },
                                    [&]
                                    {
                                        auto upperArea = var(
                                            areaBelow(upper.get(), slope_.get()));
                                        auto lowerArea = var(
                                            areaBelow(lower.get(), slope_.get()));
                                        value = (upperArea.get() - lowerArea.get())
                                                >> toCoverage;
                                    });
                            });

                        return value.get();
                    };

                    auto row = var(lowest.get());

                    loop(row.get() <= highest.get(),
                         [&]
                         {
                             auto minor = var(centreRow.get() + row.get());

                             ifThen(
                                 minor.get() >= 0 && minor.get() < minorSize.get(),
                                 [&]
                                 {
                                     auto value = var(0u);

                                     ifThen(
                                         atEnd.get(),
                                         [&]
                                         {
                                             auto index = var(minor.get()
                                                              - endFirstRow.get());
                                             ifThen(index.get() >= 0
                                                        && index.get() < 6,
                                                    [&]
                                                    {
                                                        value = unpack(
                                                            endBase.get(),
                                                            min(toUInt(index.get()),
                                                                5u));
                                                    });
                                         },
                                         [&]
                                         {
                                             auto p = var(profile(row.get()));
                                             value = unpack(
                                                 tableBase,
                                                 toUInt(min(max(p.get(), integer(0)),
                                                            integer(256))));
                                         });

                                     add(select(isYMajor.get(),
                                                minor.get(),
                                                column.get()),
                                         select(isYMajor.get(),
                                                column.get(),
                                                minor.get()),
                                         value.get(),
                                         !atEnd.get());
                                 });

                             row += 1;
                         });
                },
                [&]
                {
                    auto left_ = var(signedField(left));
                    auto columns = var(toUInt(signedField(right) - left_.get() + 1));
                    auto pixelIndex = var(toUInt(k.get()));
                    auto px =
                        var(left_.get() + toInt(pixelIndex.get() % columns.get()));
                    auto py = var(signedField(itemFirst)
                                  + toInt(pixelIndex.get() / columns.get()));
                    auto classOf = [&](const Int& pixel, int firstWord, int lastWord)
                    {
                        return select(pixel == signedField(firstWord),
                                      integer(0),
                                      select(pixel == signedField(lastWord),
                                             integer(2),
                                             integer(1)));
                    };
                    auto index =
                        var(toUInt(classOf(py.get(), firstRow, lastRow) * 3
                                   + classOf(px.get(), firstColumn, lastColumn)));
                    add(px.get(),
                        py.get(),
                        unpack(record.get() + unsignedInteger(values), index.get()),
                        unsignedInteger(1u) != 0u);
                });
        });
}

void PaintKernelBase::definePixel(
    const std::function<void(const PixelPlace& pixel, Var<UInt>& source)>& paint)
{
    auto thread = var(threadId() + firstPixel);
    auto index = var(select(thread.get() < pixelCount, thread.get(), firstPixel));

    ifThen(
        thread.get() < pixelCount,
        [&]
        {
            auto x = var(rectLeft + index.get() % rectWidth);
            auto y = var(rectTop + index.get() / rectWidth);
            auto usesClip =
                clipRule != noClip || mode == clipMode || mode == setClipMode;
            auto pixel = var(select(usesClip, y.get() * canvasWidth + x.get(), 0u));
            auto targetPixel = var(targetBase + y.get() * targetWidth + x.get());
            auto wx = var(x.get() - windowLeft);
            auto wy = var(y.get() - windowTop);
            auto inside =
                var(select(wx.get() < windowWidth && wy.get() < windowRows, 1u, 0u));
            auto crosses = var(select(coverageIsLines != 0u, inside.get(), 0u));
            auto rowOffset =
                var(select(crosses.get() != 0u, 0u, wy.get() * windowWidth));
            auto at = var(select(
                inside.get() != 0u, coverageBase + rowOffset.get() + wx.get(), 0u));
            auto source = var(select(inside.get() != 0u, coverage[at.get()], 0u));
            auto rowAt = var(select(
                crosses.get() != 0u, coverageBase + windowWidth + wy.get(), 0u));

            ifThen(crosses.get() != 0u,
                   [&]
                   {
                       auto column = var(source.get());
                       auto row = var(coverage[rowAt.get()]);
                       auto columnPlain = var(column.get() & 255u);
                       auto rowPlain = var(row.get() & 255u);
                       source =
                           select(rowPlain.get() == 255u,
                                  column.get() >> 8u,
                                  select(columnPlain.get() == 255u,
                                         row.get() >> 8u,
                                         columnPlain.get() * rowPlain.get() / 255u));
                   });

            auto sumsAt = var(
                select(resolveSums != 0u || mode == ribbonMode,
                       sumsBase
                           + ((y.get() - sumsTop) * sumsWidth + (x.get() - sumsLeft))
                                 * unsignedInteger(hairlineSumWords),
                       0u));

            ifThen(resolveSums != 0u,
                   [&]
                   {
                       auto at = sumsAt.get();
                       auto largest = var(sums.load(at));
                       auto line =
                           var(min(largest.get()
                                       + ((sums.load(at + 1u) - largest.get()) >> 2u)
                                       + sums.load(at + 2u),
                                   255u));
                       auto ribbon = var(min(sums.load(at + 3u), 255u));
                       auto scaled = var((hairline[tableBase + (ribbon.get() >> 1u)]
                                          >> ((ribbon.get() & 1u) * 16u))
                                         & 0xFFFFu);
                       source = min(line.get() + scaled.get(), 255u);

                       for (auto word = 0u; word < (unsigned) hairlineSumWords;
                            ++word)
                           write(sums, at + word, 0u);
                   });

            ifThen(mode == ribbonMode && source.get() != 0u,
                   [&] { atomicAdd(sums, sumsAt.get() + 3u, source.get()); });

            paint({pixel.get(), targetPixel.get()}, source);
        });
}

void PaintKernelBase::applyClip(const UInt& pixel, Var<UInt>& source)
{
    auto slotPixel = var(clipBase + pixel);
    ifThen(clipRule == clipToNearest,
           [&] { source = (source.get() * clip[slotPixel.get()] + 127u) / 255u; });
    ifThen(clipRule == clipRoundingDown,
           [&] { source = source.get() * clip[slotPixel.get()] / 255u; });
}

PaintKernel::PaintKernel()
{
    compile();
}

void PaintKernel::define()
{
    definePixel(
        [&](const PixelPlace& pixel, Var<UInt>& source)
        {
            const auto& i = pixel.onCanvas;
            const auto& at = pixel.inTarget;
            auto slotPixel = var(clipBase + i);

            ifThen(mode == setClipMode,
                   [&] { write(clip, slotPixel.get(), source.get()); });

            ifThen(mode == clipMode,
                   [&]
                   {
                       write(clip,
                             slotPixel.get(),
                             (clip[sourceClipBase + i] * source.get() + 127u)
                                 / 255u);
                   });

            ifThen(mode == paintMode || mode == colorMode,
                   [&] { applyClip(i, source); });

            ifThen(mode == paintMode,
                   [&]
                   {
                       auto destination = target[at];
                       write(target,
                             at,
                             source.get()
                                 + destination * (255u - source.get()) / 255u);
                   });

            ifThen(mode == colorMode && source.get() != 0u,
                   [&]
                   {
                       write(target,
                             at,
                             basicBlend({target[at], color, source.get(), blend}));
                   });
        });
}

AdvancedPaintKernel::AdvancedPaintKernel()
{
    compile();
}

void AdvancedPaintKernel::define()
{
    auto paint = [&](const PixelPlace& pixel, Var<UInt>& source)
    {
        const auto& at = pixel.inTarget;
        applyClip(pixel.onCanvas, source);
        ifThen(source.get() != 0u,
               [&]
               {
                   write(target,
                         at,
                         advancedBlend({target[at], color, source.get(), blend}));
               });
    };

    definePixel(paint);
}
} // namespace eacp::CanvasGPU
