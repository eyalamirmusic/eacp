#pragma once

#include <eacp/Canvas/Coverage.h>
#include <eacp/Canvas/FixedPoint.h>

#include <algorithm>
#include <tuple>

// The definition of accumulateCoverage: every pair of pieces tested for a
// crossing, every piece sorted in every slab.
namespace CanvasTesting::ReferenceCoverage
{
using namespace eacp;
using namespace eacp::Canvas;
using namespace eacp::Canvas::FixedPoint;

struct RowCounts
{
    int rows = 0;
    int crossed = 0;
    int tied = 0;
};

constexpr auto extraBits = 8;
constexpr auto fineBits = subpixelBits + extraBits;
constexpr auto finePixel = std::int64_t {1} << fineBits;
constexpr auto valueShift = 1 + 2 * fineBits - 8;

struct FinePiece
{
    std::int64_t x0, y0, x1, y1;
    std::int64_t yLo, yHi;
    int direction;
};

inline std::int64_t xAt(const FinePiece& p, std::int64_t y)
{
    if (y == p.y0)
        return p.x0;

    if (y == p.y1)
        return p.x1;

    return p.x0 + roundDiv((p.x1 - p.x0) * (y - p.y0), p.y1 - p.y0);
}

inline bool isInside(int winding, FillRule rule)
{
    return rule == FillRule::evenOdd ? (winding & 1) != 0 : winding != 0;
}

class RowAccumulator
{
public:
    RowAccumulator(int widthToUse, FillRule ruleToUse, RowCounts& countsToUse)
        : width(widthToUse)
        , rule(ruleToUse)
        , counts(countsToUse)
    {
        cover.resize(width + 1, 0);
        area.resize(width + 1, 0);
    }

    void accumulate(const Vector<EdgePiece>& rowPieces, int row)
    {
        std::fill(cover.begin(), cover.end(), 0);
        std::fill(area.begin(), area.end(), 0);

        convert(rowPieces, row);
        runs.clear();
        runs.resize(pieces.size(), Run {});

        auto ys = slabBoundaries();
        auto crossings = Vector<Crossing> {};
        auto tied = false;

        for (auto s = 1; s < ys.size(); ++s)
        {
            auto ya = ys[s - 1];
            auto yb = ys[s];
            crossings.clear();

            for (auto i = 0; i < pieces.size(); ++i)
            {
                const auto& p = pieces[i];

                if (p.yLo <= ya && p.yHi >= yb)
                {
                    auto xa = xAt(p, ya);
                    auto xb = xAt(p, yb);
                    crossings.add({xa + xb, xa, xb, p.direction, i});
                }
            }

            auto isBefore = [](const Crossing& a, const Crossing& b)
            {
                return std::tie(a.sum, a.xa, a.xb, a.direction)
                       < std::tie(b.sum, b.xa, b.xb, b.direction);
            };
            auto isBeforeOrLower = [&](const Crossing& a, const Crossing& b)
            { return isBefore(a, b) || (!isBefore(b, a) && a.index < b.index); };
            std::sort(crossings.begin(), crossings.end(), isBeforeOrLower);

            for (auto i = 1; i < crossings.size(); ++i)
                tied = tied || !isBefore(crossings[i - 1], crossings[i]);

            auto winding = 0;

            for (const auto& c: crossings)
            {
                auto before = isInside(winding, rule);
                winding += c.direction;
                auto after = isInside(winding, rule);

                if (before != after)
                    extendRun(c.index, ya, yb, after ? 1 : -1);
            }
        }

        for (auto i = 0; i < runs.size(); ++i)
            flushRun(i);

        ++counts.rows;
        counts.tied += tied ? 1 : 0;
    }

    void write(Mask& mask, int rowFromTop) const
    {
        auto cumulative = std::int64_t {0};

        for (auto x = 0; x < width; ++x)
        {
            cumulative += cover[x];
            auto doubledArea = cumulative * 2 * finePixel - area[x];
            auto value = doubledArea >> valueShift;
            mask.at(x, rowFromTop) = (std::uint8_t) std::clamp(
                value, std::int64_t {0}, std::int64_t {255});
        }
    }

private:
    struct Run
    {
        std::int64_t from = 0;
        std::int64_t to = 0;
        int sign = 0;
    };

    struct Crossing
    {
        std::int64_t sum, xa, xb;
        int direction;
        int index;
    };

    void convert(const Vector<EdgePiece>& rowPieces, int row)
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
                        std::min(y0, y1),
                        std::max(y0, y1),
                        y1 > y0 ? 1 : -1});
        }
    }

    Vector<std::int64_t> slabBoundaries()
    {
        auto ys = Vector<std::int64_t> {};
        auto crossed = false;

        for (const auto& p: pieces)
        {
            ys.add(p.y0);
            ys.add(p.y1);
        }

        for (auto i = 0; i < pieces.size(); ++i)
        {
            const auto& a = pieces[i];

            for (auto j = i + 1; j < pieces.size(); ++j)
            {
                const auto& b = pieces[j];
                auto lo = std::max(a.yLo, b.yLo);
                auto hi = std::min(a.yHi, b.yHi);

                if (hi <= lo)
                    continue;

                auto dLo = xAt(a, lo) - xAt(b, lo);
                auto dHi = xAt(a, hi) - xAt(b, hi);

                if (dLo == 0 || dHi == 0 || (dLo < 0) == (dHi < 0))
                    continue;

                auto y = lo + roundDiv(dLo * (hi - lo), dLo - dHi);
                crossed = true;

                if (lo < y && y < hi)
                    ys.add(y);
            }
        }

        std::sort(ys.begin(), ys.end());
        ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
        counts.crossed += crossed ? 1 : 0;
        return ys;
    }

    void extendRun(int index, std::int64_t from, std::int64_t to, int sign)
    {
        auto& run = runs[index];

        if (run.sign == sign && run.to == from)
        {
            run.to = to;
            return;
        }

        flushRun(index);
        run = {from, to, sign};
    }

    void flushRun(int index)
    {
        auto& run = runs[index];

        if (run.sign == 0)
            return;

        const auto& p = pieces[index];
        auto xFrom = xAt(p, run.from);
        auto xTo = xAt(p, run.to);

        if (run.sign > 0)
            addBoundary(xFrom, run.from, xTo, run.to);
        else
            addBoundary(xTo, run.to, xFrom, run.from);

        run = {};
    }

    void addBoundary(std::int64_t xa,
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

    void addWithinColumn(std::int64_t xu,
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

        if (column < 0)
        {
            cover[0] += dy;
            return;
        }

        cover[(int) column] += dy;
        area[(int) column] += dy * (xu + xv - 2 * column * finePixel);
    }

    int width;
    FillRule rule;
    RowCounts& counts;
    Vector<FinePiece> pieces;
    Vector<Run> runs;
    Vector<std::int64_t> cover;
    Vector<std::int64_t> area;
};

inline Mask
    accumulateCoverage(const EdgePieces& pieces, FillRule rule, RowCounts& counts)
{
    auto mask = Mask {pieces.width, pieces.height};
    auto accumulator = RowAccumulator {pieces.width, rule, counts};

    for (auto row = 0; row < pieces.height; ++row)
    {
        if (pieces.rows[row].empty())
            continue;

        accumulator.accumulate(pieces.rows[row], row);
        accumulator.write(mask, pieces.height - 1 - row);
    }

    return mask;
}
} // namespace CanvasTesting::ReferenceCoverage
