#include "CoverageKernels.h"

namespace eacp::CanvasGPU
{
using namespace GPU;

namespace
{
// Coverage works on a grid of 2^-20 pixel within one pixel row, as
// eacp-canvas's Coverage.cpp does: pieces arrive in 1/4096 pixel.
constexpr auto extraBits = 8;
constexpr auto fineBits = 20;
constexpr auto finePixel = 1 << fineBits;
constexpr auto subpixelScale = 4096;

constexpr auto crossingWords = 5u;
constexpr auto runWords = 3u;

std::int64_t slabBoundaryWords(std::int64_t pieces)
{
    return 2 * pieces + pieces * (pieces - 1) / 2;
}
} // namespace

std::int64_t coverageScratchWords(int pieces, int width)
{
    if (pieces == 0)
        return 0;

    auto n = (std::int64_t) pieces;
    return slabBoundaryWords(n) + (crossingWords + runWords) * n
           + 3 * ((std::int64_t) width + 1);
}

CoverageKernel::CoverageKernel()
{
    compile();
}

void CoverageKernel::define()
{
    auto row = threadId();

    // Signed 64-bit values are UInt2 (low word, high word), two's complement.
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

    // The exact product of two Ints, from four 16 x 16-bit partial products.
    auto multiply64 = function<UInt2(Int, Int)>(
        "multiply64",
        [&](Int a, Int b)
        {
            auto ua = toUInt(abs(a));
            auto ub = toUInt(abs(b));
            auto a0 = ua & 0xffffu;
            auto a1 = ua >> 16u;
            auto b0 = ub & 0xffffu;
            auto b1 = ub >> 16u;
            auto low = a0 * b0;
            auto cross0 = a1 * b0;
            auto cross1 = a0 * b1;
            auto middle = (low >> 16u) + (cross0 & 0xffffu) + (cross1 & 0xffffu);
            auto product =
                uint2((low & 0xffffu) | (middle << 16u),
                      a1 * b1 + (cross0 >> 16u) + (cross1 >> 16u) + (middle >> 16u));
            return select((a < 0) != (b < 0), negate64(product), product);
        });

    // (quotient, remainder) of a non-negative 64-bit value by a 32-bit divisor,
    // for a quotient that fits 32 bits (the high word below the divisor):
    // restoring division over the low word, the remainder's 33rd bit carried.
    auto divide64 = function<UInt2(UInt2, UInt)>(
        "divide64",
        [&](UInt2 magnitude, UInt divisor)
        {
            auto quotient = var(0u);
            auto remainder = var(magnitude.y());
            auto bit = var(32u);

            loop(bit.get() > 0u,
                 [&]
                 {
                     bit -= 1u;
                     auto carry = var(remainder.get() >> 31u);
                     auto shifted = var((remainder.get() << 1u)
                                        | ((magnitude.x() >> bit.get()) & 1u));
                     auto take = var(carry.get() != 0u || shifted.get() >= divisor);
                     remainder =
                         select(take.get(), shifted.get() - divisor, shifted.get());
                     quotient =
                         quotient.get() | select(take.get(), 1u << bit.get(), 0u);
                 });

            return uint2(quotient.get(), remainder.get());
        });

    // FixedPoint::roundDiv(numerator, divisor) with the divisor given as its
    // magnitude and whether it is negative.
    auto roundDivide = function<Int(UInt2, UInt, UInt)>(
        "roundDivide",
        [&](UInt2 numerator, UInt divisor, UInt divisorIsNegative)
        {
            auto value =
                var(select(divisorIsNegative != 0u, negate64(numerator), numerator));
            auto negative = var(toInt(value.get().y()) < 0);
            auto parts = var(
                divide64(select(negative.get(), negate64(value.get()), value.get()),
                         divisor));
            auto quotient = var(toInt(parts.get().x()));
            auto remainder = var(parts.get().y());

            ifThen(negative.get(),
                   [&]
                   {
                       ifThen(
                           remainder.get() != 0u,
                           [&]
                           {
                               quotient = -quotient.get() - 1;
                               remainder = divisor - remainder.get();
                           },
                           [&] { quotient = -quotient.get(); });
                   });

            return quotient.get()
                   + select(remainder.get() >= divisor - remainder.get(), 1, 0);
        });

    // A piece's ends on the fine grid, y from the bottom of its row.
    auto pieceFine =
        function<Int4(UInt, Int)>("pieceFine",
                                  [&](UInt index, Int rowBase)
                                  {
                                      auto p = pieces.read4(index);
                                      return int4(p.x() << extraBits,
                                                  (p.y() - rowBase) << extraBits,
                                                  p.z() << extraBits,
                                                  (p.w() - rowBase) << extraBits);
                                  });

    auto xAt = function<Int(Int4, Int)>(
        "xAt",
        [&](Int4 p, Int y)
        {
            ifThen(y == p.y(), [&] { returnEarly(p.x()); });
            ifThen(y == p.w(), [&] { returnEarly(p.z()); });

            auto dy = p.w() - p.y();
            return p.x()
                   + roundDivide(multiply64(p.z() - p.x(), y - p.y()),
                                 toUInt(abs(dy)),
                                 select(dy < 0, 1u, 0u));
        });

    auto addWithinColumn = function<void(Int4, UInt, UInt, UInt)>(
        "addWithinColumn",
        [&](Int4 segment, UInt coverBase, UInt areaBase, UInt columns)
        {
            auto xu = segment.x();
            auto yu = segment.y();
            auto xv = segment.z();
            auto yv = segment.w();
            auto dy = var(yv - yu);
            ifThen(dy.get() == 0, [&] { returnEarly(); });

            auto column = var(min(xu, xv) >> fineBits);
            ifThen(column.get() >= toInt(columns), [&] { returnEarly(); });

            ifThen(column.get() < 0,
                   [&]
                   {
                       write(scratch, coverBase, scratch[coverBase] + dy.get());
                       returnEarly();
                   });

            auto at = var(coverBase + toUInt(column.get()));
            write(scratch, at.get(), scratch[at.get()] + dy.get());

            auto left = column.get() * finePixel;
            auto areaAt = var(areaBase + 2u * toUInt(column.get()));
            auto added = var(multiply64(dy.get(), (xu - left) + (xv - left)));
            auto sum = var(add64(uint2(toUInt(scratch[areaAt.get()]),
                                       toUInt(scratch[areaAt.get() + 1u])),
                                 added.get()));
            write(scratch, areaAt.get(), toInt(sum.get().x()));
            write(scratch, areaAt.get() + 1u, toInt(sum.get().y()));
        });

    auto addBoundary = function<void(Int4, UInt, UInt, UInt)>(
        "addBoundary",
        [&](Int4 boundary, UInt coverBase, UInt areaBase, UInt columns)
        {
            auto xa = boundary.x();
            auto ya = boundary.y();
            auto xb = boundary.z();
            auto yb = boundary.w();
            ifThen(ya == yb, [&] { returnEarly(); });

            auto xu = var(xa);
            auto yu = var(ya);

            auto crossAt = [&](const Int& x)
            {
                auto y = var(ya
                             + roundDivide(multiply64(yb - ya, x - xa),
                                           toUInt(abs(xb - xa)),
                                           select(xb < xa, 1u, 0u)));
                addWithinColumn(int4(xu.get(), yu.get(), x, y.get()),
                                coverBase,
                                areaBase,
                                columns);
                xu = x;
                yu = y.get();
            };

            ifThen(xb > xa,
                   [&]
                   {
                       auto x = var(((xa >> fineBits) + 1) << fineBits);
                       loop(x.get() < xb,
                            [&]
                            {
                                crossAt(x.get());
                                x += finePixel;
                            });
                   });

            ifThen(xb < xa,
                   [&]
                   {
                       auto x =
                           var((((xa + finePixel - 1) >> fineBits) - 1) << fineBits);
                       loop(x.get() > xb,
                            [&]
                            {
                                crossAt(x.get());
                                x -= finePixel;
                            });
                   });

            addWithinColumn(
                int4(xu.get(), yu.get(), xb, yb), coverBase, areaBase, columns);
        });

    // (from, to, sign) per piece: the stretch of a piece's height where it
    // bounds the fill, flushed into cover and area as one boundary.
    auto flushRun = function<void(UInt, UInt, UInt, UInt, Int, UInt)>(
        "flushRun",
        [&](UInt run,
            UInt piece,
            UInt coverBase,
            UInt areaBase,
            Int rowBase,
            UInt columns)
        {
            auto sign = var(scratch[run + 2u]);
            ifThen(sign.get() == 0, [&] { returnEarly(); });

            auto from = var(scratch[run]);
            auto to = var(scratch[run + 1u]);
            auto p = var(pieceFine(piece, rowBase));
            auto xFrom = var(xAt(p.get(), from.get()));
            auto xTo = var(xAt(p.get(), to.get()));

            ifThen(
                sign.get() > 0,
                [&]
                {
                    addBoundary(int4(xFrom.get(), from.get(), xTo.get(), to.get()),
                                coverBase,
                                areaBase,
                                columns);
                },
                [&]
                {
                    addBoundary(int4(xTo.get(), to.get(), xFrom.get(), from.get()),
                                coverBase,
                                areaBase,
                                columns);
                });

            write(scratch, run, 0);
            write(scratch, run + 1u, 0);
            write(scratch, run + 2u, 0);
        });

    auto forEach = [&](const UInt& count, auto&& body)
    {
        auto i = var(0u);
        loop(i.get() < count,
             [&]
             {
                 body(i.get());
                 i += 1u;
             });
    };

    auto record = var(rows.read4(row));
    auto first = var(record.get().x());
    auto count = var(record.get().y());
    auto base = var(record.get().z());
    auto outRow = var((height - 1u - row) * width);

    ifThen(count.get() == 0u,
           [&]
           {
               forEach(width,
                       [&](const UInt& x)
                       { write(coverage, outRow.get() + x, 0u); });
               returnEarly();
           });

    auto n = count.get();
    auto ysBase = var(base.get());
    auto crossBase = var(ysBase.get() + 2u * n + n * (n - 1u) / 2u);
    auto runBase = var(crossBase.get() + crossingWords * n);
    auto coverBase = var(runBase.get() + runWords * n);
    auto areaBase = var(coverBase.get() + width + 1u);
    auto rowBase = var(toInt(row) * subpixelScale);

    forEach(runWords * n,
            [&](const UInt& i) { write(scratch, runBase.get() + i, 0); });
    forEach(width + 1u,
            [&](const UInt& x)
            {
                write(scratch, coverBase.get() + x, 0);
                write(scratch, areaBase.get() + 2u * x, 0);
                write(scratch, areaBase.get() + 2u * x + 1u, 0);
            });

    // Slab boundaries: every end, and every crossing of two pieces.
    auto ysCount = var(0u);

    auto addY = [&](const Int& y)
    {
        write(scratch, ysBase.get() + ysCount.get(), y);
        ysCount += 1u;
    };

    forEach(n,
            [&](const UInt& i)
            {
                auto p = var(pieceFine(first.get() + i, rowBase.get()));
                addY(p.get().y());
                addY(p.get().w());
            });

    forEach(
        n,
        [&](const UInt& i)
        {
            auto a = var(pieceFine(first.get() + i, rowBase.get()));
            auto j = var(i + 1u);

            loop(j.get() < n,
                 [&]
                 {
                     auto b = var(pieceFine(first.get() + j.get(), rowBase.get()));
                     auto pa = a.get();
                     auto pb = b.get();
                     auto lo = var(max(min(pa.y(), pa.w()), min(pb.y(), pb.w())));
                     auto hi = var(min(max(pa.y(), pa.w()), max(pb.y(), pb.w())));

                     ifThen(
                         hi.get() > lo.get(),
                         [&]
                         {
                             auto dLo = var(xAt(pa, lo.get()) - xAt(pb, lo.get()));
                             auto dHi = var(xAt(pa, hi.get()) - xAt(pb, hi.get()));
                             auto opposite = dLo.get() != 0 && dHi.get() != 0
                                             && ((dLo.get() < 0) != (dHi.get() < 0));

                             ifThen(opposite,
                                    [&]
                                    {
                                        auto divisor = toUInt(abs(dLo.get()))
                                                       + toUInt(abs(dHi.get()));
                                        auto y =
                                            var(lo.get()
                                                + roundDivide(
                                                    multiply64(dLo.get(),
                                                               hi.get() - lo.get()),
                                                    divisor,
                                                    select(dLo.get() < 0, 1u, 0u)));

                                        ifThen(lo.get() < y.get()
                                                   && y.get() < hi.get(),
                                               [&] { addY(y.get()); });
                                    });
                         });

                     j += 1u;
                 });
        });

    // Sorted, then without repeats.
    forEach(ysCount.get(),
            [&](const UInt& i)
            {
                auto key = var(scratch[ysBase.get() + i]);
                auto at = var(i);

                loop(at.get() > 0u,
                     [&]
                     {
                         auto previous = var(scratch[ysBase.get() + at.get() - 1u]);
                         ifThen(previous.get() <= key.get(), [&] { breakLoop(); });
                         write(scratch, ysBase.get() + at.get(), previous.get());
                         at -= 1u;
                     });

                write(scratch, ysBase.get() + at.get(), key.get());
            });

    auto distinct = var(0u);

    forEach(ysCount.get(),
            [&](const UInt& i)
            {
                auto y = var(scratch[ysBase.get() + i]);
                auto last = select(
                    distinct.get() == 0u, distinct.get(), distinct.get() - 1u);
                auto isNew =
                    distinct.get() == 0u || scratch[ysBase.get() + last] != y.get();

                ifThen(isNew,
                       [&]
                       {
                           write(scratch, ysBase.get() + distinct.get(), y.get());
                           distinct += 1u;
                       });
            });

    auto isInside = [&](const Int& winding)
    { return select(evenOdd != 0u, (winding & 1) != 0, winding != 0); };

    auto slab = var(1u);

    loop(
        slab.get() < distinct.get(),
        [&]
        {
            auto ya = var(scratch[ysBase.get() + slab.get() - 1u]);
            auto yb = var(scratch[ysBase.get() + slab.get()]);
            auto crossings = var(0u);

            forEach(
                n,
                [&](const UInt& i)
                {
                    auto p = var(pieceFine(first.get() + i, rowBase.get()));
                    auto yLo = min(p.get().y(), p.get().w());
                    auto yHi = max(p.get().y(), p.get().w());

                    ifThen(
                        yLo <= ya.get() && yHi >= yb.get(),
                        [&]
                        {
                            auto xa = var(xAt(p.get(), ya.get()));
                            auto xb = var(xAt(p.get(), yb.get()));
                            auto sum = var(toUInt(xa.get()) + toUInt(xb.get()));
                            auto direction =
                                var(select(p.get().w() > p.get().y(), 1, -1));
                            auto at = var(crossings.get());

                            loop(
                                at.get() > 0u,
                                [&]
                                {
                                    auto previous =
                                        var(crossBase.get()
                                            + crossingWords * (at.get() - 1u));
                                    auto pSum = toUInt(scratch[previous.get()]);
                                    auto pXa = scratch[previous.get() + 1u];
                                    auto pXb = scratch[previous.get() + 2u];
                                    auto pDirection = scratch[previous.get() + 3u];

                                    auto before =
                                        sum.get() < pSum
                                        || (sum.get() == pSum
                                            && (xa.get() < pXa
                                                || (xa.get() == pXa
                                                    && (xb.get() < pXb
                                                        || (xb.get() == pXb
                                                            && direction.get()
                                                                   < pDirection)))));

                                    ifThen(!before, [&] { breakLoop(); });

                                    auto into = var(previous.get() + crossingWords);
                                    forEach(unsignedInteger(crossingWords),
                                            [&](const UInt& w)
                                            {
                                                write(scratch,
                                                      into.get() + w,
                                                      scratch[previous.get() + w]);
                                            });
                                    at -= 1u;
                                });

                            auto into =
                                var(crossBase.get() + crossingWords * at.get());
                            write(scratch, into.get(), toInt(sum.get()));
                            write(scratch, into.get() + 1u, xa.get());
                            write(scratch, into.get() + 2u, xb.get());
                            write(scratch, into.get() + 3u, direction.get());
                            write(scratch, into.get() + 4u, toInt(i));
                            crossings += 1u;
                        });
                });

            auto winding = var(0);

            forEach(
                crossings.get(),
                [&](const UInt& c)
                {
                    auto at = var(crossBase.get() + crossingWords * c);
                    auto before = var(isInside(winding.get()));
                    winding += scratch[at.get() + 3u];
                    auto after = var(isInside(winding.get()));

                    ifThen(before.get() != after.get(),
                           [&]
                           {
                               auto piece = var(toUInt(scratch[at.get() + 4u]));
                               auto sign = var(select(after.get(), 1, -1));
                               auto run =
                                   var(runBase.get() + runWords * piece.get());
                               auto extends = scratch[run.get() + 2u] == sign.get()
                                              && scratch[run.get() + 1u] == ya.get();

                               ifThen(
                                   extends,
                                   [&] { write(scratch, run.get() + 1u, yb.get()); },
                                   [&]
                                   {
                                       flushRun(run.get(),
                                                first.get() + piece.get(),
                                                coverBase.get(),
                                                areaBase.get(),
                                                rowBase.get(),
                                                width);
                                       write(scratch, run.get(), ya.get());
                                       write(scratch, run.get() + 1u, yb.get());
                                       write(scratch, run.get() + 2u, sign.get());
                                   });
                           });
                });

            slab += 1u;
        });

    forEach(n,
            [&](const UInt& i)
            {
                flushRun(runBase.get() + runWords * i,
                         first.get() + i,
                         coverBase.get(),
                         areaBase.get(),
                         rowBase.get(),
                         width);
            });

    // min(floor(doubled area * 256 / 2), 255): the doubled area in units of
    // 2^-40 pixel, shifted right by 33.
    auto cumulative = var(0);

    forEach(width,
            [&](const UInt& x)
            {
                cumulative += scratch[coverBase.get() + x];
                auto c = cumulative.get();
                auto covered = uint2(toUInt(c) << 21u, toUInt(c >> 11));
                auto area = uint2(toUInt(scratch[areaBase.get() + 2u * x]),
                                  toUInt(scratch[areaBase.get() + 2u * x + 1u]));
                auto doubled = var(add64(covered, negate64(area)));
                auto value = min(max(toInt(doubled.get().y()) >> 1, 0), 255);
                write(coverage, outRow.get() + x, toUInt(value));
            });
}

PaintKernel::PaintKernel()
{
    compile();
}

void PaintKernel::define()
{
    auto i = threadId();

    ifThen(
        i < pixelCount,
        [&]
        {
            auto source = var(coverage[i]);

            ifThen(mode == setClipMode, [&] { write(clip, i, source.get()); });

            ifThen(mode == clipMode,
                   [&] { write(clip, i, (clip[i] * source.get() + 127u) / 255u); });

            ifThen(
                mode == paintMode,
                [&]
                {
                    ifThen(hasClip != 0u,
                           [&] { source = (source.get() * clip[i] + 127u) / 255u; });

                    auto destination = target[i];
                    write(target,
                          i,
                          source.get() + destination * (255u - source.get()) / 255u);
                });
        });
}
} // namespace eacp::CanvasGPU
