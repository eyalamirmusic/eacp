#include "Coverage.h"
#include "FixedPoint.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <tuple>

namespace eacp::Canvas
{
using namespace FixedPoint;

namespace
{
constexpr auto extraBits = 8;
constexpr auto fineBits = subpixelBits + extraBits;
constexpr auto finePixel = std::int64_t {1} << fineBits;
constexpr auto valueShift = 1 + 2 * fineBits - 8;
constexpr auto columnsPerWord = 32;
constexpr auto noPiece = -1;
constexpr auto neverMeasured = -1;

// A gap of two grid units between rounded positions is more than one unit
// between the exact ones.
constexpr auto clearGap = std::int64_t {2};

struct RowPiece
{
    std::int64_t x0, y0, x1, y1;
    std::int64_t xLo, xHi, yLo, yHi;
    int direction;

    int clearOf = noPiece;
    int measuredSlab = neverMeasured;
    std::int64_t xBottom = 0;
    std::int64_t xTop = 0;

    int windingAfter = 0;
    int runSign = 0;
    std::int64_t runFrom = 0;
};

bool isVertical(const RowPiece& p)
{
    return p.x0 == p.x1;
}

std::int64_t xAt(const RowPiece& p, std::int64_t y)
{
    if (y == p.y0 || isVertical(p))
        return p.x0;

    if (y == p.y1)
        return p.x1;

    return p.x0 + roundDiv((p.x1 - p.x0) * (y - p.y0), p.y1 - p.y0);
}

std::int64_t gapAt(const RowPiece& left, const RowPiece& right, std::int64_t y)
{
    return xAt(right, y) - xAt(left, y);
}

bool isInside(int winding, FillRule rule)
{
    return rule == FillRule::evenOdd ? (winding & 1) != 0 : winding != 0;
}

std::uint8_t pixelValue(std::int64_t cover, std::int64_t area)
{
    auto value = (cover * 2 * finePixel - area) >> valueShift;
    return (std::uint8_t) std::clamp(value, std::int64_t {0}, std::int64_t {255});
}

// Sweeps a pixel row upwards, a slab between piece ends and crossings at a
// time, keeping the pieces of the slab in order from left to right.
class RowAccumulator
{
public:
    void prepare(int widthToUse, FillRule ruleToUse);
    void accumulate(const RowPieces& rowPieces, int row);
    void resolve(std::uint8_t* pixels);

private:
    struct Slab
    {
        int index = 0;
        std::int64_t bottom = 0;
        std::int64_t top = 0;
    };

    struct Crossing
    {
        std::int64_t sum, xa, xb;
        int direction;
        int index;
    };

    struct PieceKey
    {
        std::int64_t position;
        int index;
    };

    // The positions in active from first to last.
    struct PositionRange
    {
        bool isEmpty() const { return last < first; }
        bool contains(int i) const { return first <= i && i <= last; }

        void include(int i)
        {
            first = std::min(first, i);
            last = std::max(last, i);
        }

        void insertAt(int i)
        {
            if (isEmpty())
                return;

            first += first >= i ? 1 : 0;
            last += last >= i ? 1 : 0;
        }

        int first = std::numeric_limits<int>::max();
        int last = -1;
    };

    static void sortKeys(Vector<PieceKey>& keys);

    void convert(const RowPieces& rowPieces, int row);
    void orderPieces();
    void findSlabEdges();
    void addCrossingHeight(const RowPiece& a, const RowPiece& b);

    void sweep();
    void removeEnded(std::int64_t y);
    void addStarted();
    void insertActive(int index);
    void sortActive();
    void sortTiedActive();
    void measure(RowPiece& piece) const;
    int compare(int a, int b);
    bool isClearlyLeft(const RowPiece& left, const RowPiece& right) const;

    void updateRuns();
    void endRun(RowPiece& piece, std::int64_t to);
    void addBoundary(std::int64_t xa,
                     std::int64_t ya,
                     std::int64_t xb,
                     std::int64_t yb);
    void addWithinColumn(std::int64_t xu,
                         std::int64_t yu,
                         std::int64_t xv,
                         std::int64_t yv);

    int width = 0;
    FillRule rule = FillRule::nonZero;

    Vector<RowPiece> pieces;
    Vector<PieceKey> byLeft;
    Vector<PieceKey> byStart;
    Vector<PieceKey> byInnerStart;
    Vector<std::int64_t> slabEdges;

    Slab slab;
    Vector<int> active;
    PositionRange changed;
    PositionRange unclear;
    int nextStart = 0;
    std::int64_t lowestEnd = 0;
    Vector<Crossing> crossings;

    Vector<std::int64_t> cover;
    Vector<std::int64_t> area;
    Vector<std::uint32_t> touched;
};

// Every sum is 0 between rows.
void RowAccumulator::prepare(int widthToUse, FillRule ruleToUse)
{
    width = widthToUse;
    rule = ruleToUse;
    cover.resize(width + 1, 0);
    area.resize(width + 1, 0);
    touched.resize(width / columnsPerWord + 1, 0);
}

void RowAccumulator::accumulate(const RowPieces& rowPieces, int row)
{
    convert(rowPieces, row);
    orderPieces();
    findSlabEdges();
    sweep();
}

void RowAccumulator::convert(const RowPieces& rowPieces, int row)
{
    auto base = (std::int64_t) row * subpixelScale;
    pieces.clear();

    for (const auto& p: rowPieces)
    {
        auto x0 = p.x0 << extraBits;
        auto y0 = (p.y0 - base) << extraBits;
        auto x1 = p.x1 << extraBits;
        auto y1 = (p.y1 - base) << extraBits;
        pieces.add({x0,
                    y0,
                    x1,
                    y1,
                    std::min(x0, x1),
                    std::max(x0, x1),
                    std::min(y0, y1),
                    std::max(y0, y1),
                    y1 > y0 ? 1 : -1});
    }
}

void RowAccumulator::orderPieces()
{
    byLeft.clear();

    byInnerStart.clear();
    byStart.clear();

    for (auto i = 0; i < pieces.size(); ++i)
        byLeft.add({pieces[i].xLo, i});

    sortKeys(byLeft);

    for (const auto& key: byLeft)
    {
        auto start = pieces[key.index].yLo;
        auto& keys = start == 0 ? byStart : byInnerStart;
        keys.add({start, key.index});
    }

    sortKeys(byInnerStart);

    for (const auto& key: byInnerStart)
        byStart.add(key);
}

void RowAccumulator::sortKeys(Vector<PieceKey>& keys)
{
    auto isBefore = [](const PieceKey& a, const PieceKey& b)
    { return std::tie(a.position, a.index) < std::tie(b.position, b.index); };
    std::sort(keys.begin(), keys.end(), isBefore);
}

void RowAccumulator::findSlabEdges()
{
    slabEdges.clear();
    slabEdges.add({0, finePixel});

    for (const auto& p: pieces)
    {
        if (p.yLo != 0)
            slabEdges.add(p.yLo);

        if (p.yHi != finePixel)
            slabEdges.add(p.yHi);
    }

    for (auto i = 0; i < byLeft.size(); ++i)
    {
        const auto& a = pieces[byLeft[i].index];

        for (auto j = i + 1; j < byLeft.size(); ++j)
        {
            if (byLeft[j].position >= a.xHi)
                break;

            addCrossingHeight(a, pieces[byLeft[j].index]);
        }
    }

    std::sort(slabEdges.begin(), slabEdges.end());
    slabEdges.erase(std::unique(slabEdges.begin(), slabEdges.end()),
                    slabEdges.end());
}

void RowAccumulator::addCrossingHeight(const RowPiece& a, const RowPiece& b)
{
    auto lo = std::max(a.yLo, b.yLo);
    auto hi = std::min(a.yHi, b.yHi);

    if (hi <= lo)
        return;

    auto gapLo = gapAt(a, b, lo);
    auto gapHi = gapAt(a, b, hi);

    if (gapLo == 0 || gapHi == 0 || (gapLo < 0) == (gapHi < 0))
        return;

    auto y = lo + roundDiv(gapLo * (hi - lo), gapLo - gapHi);

    if (lo < y && y < hi)
        slabEdges.add(y);
}

void RowAccumulator::sweep()
{
    active.clear();
    nextStart = 0;
    lowestEnd = finePixel;
    unclear = {};

    for (auto s = 1; s < slabEdges.size(); ++s)
    {
        slab = {s, slabEdges[s - 1], slabEdges[s]};
        changed = {};

        removeEnded(slab.bottom);
        addStarted();
        sortActive();
        updateRuns();
    }

    removeEnded(slabEdges.back());
}

void RowAccumulator::removeEnded(std::int64_t y)
{
    if (y < lowestEnd)
        return;

    lowestEnd = finePixel;
    auto stillUnclear = PositionRange {};
    auto kept = 0;

    for (auto i = 0; i < active.size(); ++i)
    {
        auto index = active[i];
        auto& piece = pieces[index];

        if (unclear.contains(i))
            stillUnclear.include(kept);

        if (piece.yHi <= y)
        {
            endRun(piece, y);
            changed.include(kept);
        }
        else
        {
            lowestEnd = std::min(lowestEnd, piece.yHi);
            active[kept++] = index;
        }
    }

    unclear = stillUnclear;
    active.resize(kept);
}

void RowAccumulator::addStarted()
{
    for (; nextStart < byStart.size(); ++nextStart)
    {
        auto index = byStart[nextStart].index;

        if (pieces[index].yLo > slab.bottom)
            return;

        insertActive(index);
        lowestEnd = std::min(lowestEnd, pieces[index].yHi);
    }
}

void RowAccumulator::insertActive(int index)
{
    auto lo = 0;
    auto hi = active.size();

    if (hi > 0 && compare(active[hi - 1], index) < 0)
        lo = hi;

    while (lo < hi)
    {
        auto middle = (lo + hi) / 2;

        if (compare(active[middle], index) < 0)
            lo = middle + 1;
        else
            hi = middle;
    }

    active.insert(lo, index);
    changed.insertAt(lo);
    changed.include(lo);
    unclear.insertAt(lo);
}

void RowAccumulator::sortActive()
{
    auto tied = false;
    auto first = std::max(1, std::min(unclear.first, changed.first));
    auto last = std::max(unclear.last, changed.last + 1);
    unclear = {};

    for (auto i = first; i <= last && i < active.size(); ++i)
    {
        auto index = active[i];
        auto& piece = pieces[index];
        auto position = i;
        auto isClear = false;

        while (position > 0)
        {
            auto left = active[position - 1];

            if (piece.clearOf == left || isClearlyLeft(pieces[left], piece))
            {
                piece.clearOf = left;
                isClear = true;
                break;
            }

            auto order = compare(left, index);
            tied = tied || order == 0;

            if (order <= 0)
                break;

            active[position] = left;
            --position;
        }

        if (position != i)
        {
            active[position] = index;
            changed.include(position);
            changed.include(i);
            unclear.include(position);
            unclear.include(i);
            last = std::max(last, i + 1);
        }
        else if (!isClear)
            unclear.include(i);
    }

    if (tied)
    {
        sortTiedActive();
        unclear = {0, active.size() - 1};
        changed = unclear;
    }
}

void RowAccumulator::sortTiedActive()
{
    crossings.clear();

    for (auto index: active)
    {
        auto& p = pieces[index];
        measure(p);
        crossings.add({p.xBottom + p.xTop, p.xBottom, p.xTop, p.direction, index});
    }

    auto isBefore = [](const Crossing& a, const Crossing& b)
    {
        return std::tie(a.sum, a.xa, a.xb, a.direction, a.index)
               < std::tie(b.sum, b.xa, b.xb, b.direction, b.index);
    };
    std::sort(crossings.begin(), crossings.end(), isBefore);

    for (auto i = 0; i < active.size(); ++i)
        active[i] = crossings[i].index;
}

void RowAccumulator::measure(RowPiece& piece) const
{
    if (piece.measuredSlab == slab.index)
        return;

    auto continues = piece.measuredSlab == slab.index - 1;
    piece.xBottom = continues ? piece.xTop : xAt(piece, slab.bottom);
    piece.xTop = xAt(piece, slab.top);
    piece.measuredSlab = slab.index;
}

// Negative when a comes before b in this slab, 0 when nothing tells them apart.
int RowAccumulator::compare(int a, int b)
{
    auto& p = pieces[a];
    auto& q = pieces[b];

    if (p.xHi < q.xLo)
        return -1;

    if (q.xHi < p.xLo)
        return 1;

    measure(p);
    measure(q);
    auto pSum = p.xBottom + p.xTop;
    auto qSum = q.xBottom + q.xTop;

    if (pSum != qSum)
        return pSum < qSum ? -1 : 1;

    if (p.xBottom != q.xBottom)
        return p.xBottom < q.xBottom ? -1 : 1;

    return p.direction - q.direction;
}

// True only if left needs no more comparing with right from this slab up to
// where the first of them ends. Vertical pieces that tie cover the same area
// whichever comes first.
bool RowAccumulator::isClearlyLeft(const RowPiece& left, const RowPiece& right) const
{
    if (left.xHi < right.xLo)
        return true;

    if (right.xHi < left.xLo)
        return false;

    if (isVertical(left) && isVertical(right))
        return left.direction <= right.direction;

    return gapAt(left, right, slab.bottom) >= clearGap
           && gapAt(left, right, std::min(left.yHi, right.yHi)) >= clearGap;
}

void RowAccumulator::updateRuns()
{
    if (changed.isEmpty())
        return;

    auto first = changed.first;
    auto winding = first > 0 ? pieces[active[first - 1]].windingAfter : 0;

    for (auto i = first; i < active.size(); ++i)
    {
        auto& piece = pieces[active[i]];
        auto before = isInside(winding, rule);
        winding += piece.direction;
        auto after = isInside(winding, rule);
        auto sign = (int) after - (int) before;

        if (i > changed.last && piece.windingAfter == winding)
            return;

        piece.windingAfter = winding;

        if (sign == piece.runSign)
            continue;

        endRun(piece, slab.bottom);
        piece.runSign = sign;
        piece.runFrom = slab.bottom;
    }
}

void RowAccumulator::endRun(RowPiece& piece, std::int64_t to)
{
    if (piece.runSign == 0)
        return;

    auto from = piece.runFrom;
    auto xFrom = xAt(piece, from);
    auto xTo = xAt(piece, to);

    if (piece.runSign > 0)
        addBoundary(xFrom, from, xTo, to);
    else
        addBoundary(xTo, to, xFrom, from);
}

void RowAccumulator::addBoundary(std::int64_t xa,
                                 std::int64_t ya,
                                 std::int64_t xb,
                                 std::int64_t yb)
{
    if (ya == yb)
        return;

    auto xu = xa;
    auto yu = ya;

    auto crossAt = [&](std::int64_t x)
    {
        auto y = ya + roundDiv((yb - ya) * (x - xa), xb - xa);
        addWithinColumn(xu, yu, x, y);
        xu = x;
        yu = y;
    };

    if (xb > xa)
        for (auto x = (floorDiv(xa, finePixel) + 1) * finePixel; x < xb;
             x += finePixel)
            crossAt(x);
    else if (xb < xa)
        for (auto x = -(floorDiv(-xa, finePixel) + 1) * finePixel; x > xb;
             x -= finePixel)
            crossAt(x);

    addWithinColumn(xu, yu, xb, yb);
}

void RowAccumulator::addWithinColumn(std::int64_t xu,
                                     std::int64_t yu,
                                     std::int64_t xv,
                                     std::int64_t yv)
{
    auto dy = yv - yu;

    if (dy == 0)
        return;

    auto column = floorDiv(std::min(xu, xv), finePixel);

    if (column >= width)
        return;

    auto x = (int) std::max(column, std::int64_t {0});
    touched[x / columnsPerWord] |= std::uint32_t {1} << (x % columnsPerWord);
    cover[x] += dy;

    if (column >= 0)
        area[x] += dy * (xu + xv - 2 * column * finePixel);
}

// Writes the row, whose pixels are 0, and clears the sums for the next one.
void RowAccumulator::resolve(std::uint8_t* pixels)
{
    auto cumulative = std::int64_t {0};
    auto next = 0;

    auto fillUpTo = [&](int end)
    {
        if (cumulative > 0 && next < end)
            std::fill(pixels + next, pixels + end, pixelValue(cumulative, 0));
    };

    for (auto word = 0; word < touched.size(); ++word)
    {
        for (auto bits = touched[word]; bits != 0; bits &= bits - 1)
        {
            auto x = word * columnsPerWord + std::countr_zero(bits);
            fillUpTo(x);
            cumulative += cover[x];
            pixels[x] = pixelValue(cumulative, area[x]);
            cover[x] = 0;
            area[x] = 0;
            next = x + 1;
        }

        touched[word] = 0;
    }

    fillUpTo(width);
}
} // namespace

struct CoverageAccumulator::Impl
{
    RowAccumulator sums;
};

CoverageAccumulator::CoverageAccumulator() = default;

void CoverageAccumulator::accumulate(const EdgePieces& pieces,
                                     FillRule rule,
                                     const RowRange& rows,
                                     Mask& mask)
{
    auto& sums = impl->sums;
    sums.prepare(pieces.width, rule);

    for (auto row = rows.first; row < rows.end; ++row)
    {
        auto rowPieces = pieces.row(row);

        if (rowPieces.empty())
            continue;

        auto rowFromTop = pieces.height - 1 - row;
        sums.accumulate(rowPieces, row);
        sums.resolve(mask.pixels.data() + rowFromTop * pieces.width);
    }
}

Mask accumulateCoverage(const EdgePieces& pieces, FillRule rule)
{
    auto mask = Mask {pieces.width, pieces.height};
    auto accumulator = CoverageAccumulator {};
    accumulator.accumulate(pieces, rule, {0, pieces.height}, mask);

    return mask;
}
} // namespace eacp::Canvas
