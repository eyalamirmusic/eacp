#include "GradientKernels.h"
#include "BlendKernels.h"
#include "Elapsed.h"

#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <span>
#include <stdexcept>

namespace eacp::CanvasGPU
{
using namespace GPU;

namespace
{
constexpr auto linearKind = 0u;
constexpr auto radialKind = 1u;

constexpr auto plainColumns = 0u;
constexpr auto constantRowColumns = 1u;
constexpr auto halvedColumns = 2u;

// LinearGradientCells' and RadialGradientCells' fractional bits and the
// tolerances of their ends.
constexpr auto linearBits = 32;
constexpr auto linearTolerance = std::int64_t {1} << 12;
constexpr auto radialBits = 24;
constexpr auto radialTolerance = std::int64_t {1} << 4;

// Linear positions stay below this over the drawn pixels, so that their sums and
// the cell division hold in 64 bits.
constexpr auto linearPositionLimit = 2305843009213693952.0;

void putWord(Vector<std::uint32_t>& record, int at, std::uint32_t value)
{
    record[at] = value;
}

void putWide(Vector<std::uint32_t>& record, int at, std::int64_t value)
{
    auto bits = (std::uint64_t) value;
    record[at] = (std::uint32_t) bits;
    record[at + 1] = (std::uint32_t) (bits >> 32);
}

void requireInside(const std::optional<Canvas::PixelBox>& box, int width, int height)
{
    if (box
        && (box->left < 0 || box->top < 0 || box->right > width
            || box->bottom > height || box->right <= box->left
            || box->bottom <= box->top))
        throw std::invalid_argument(
            "eacp-canvas-gpu: a gradient's clip box leaves the bitmap");
}

PreparedGradient nothing()
{
    return {};
}

PreparedGradient unsupported(std::string reason)
{
    auto prepared = PreparedGradient {};
    prepared.status = PreparedGradient::Status::unsupported;
    prepared.reason = std::move(reason);
    return prepared;
}

bool isTooLarge(int width, int height)
{
    return width > ComputeCanvas::largestWidth
           || (std::int64_t) width * height > ComputeCanvas::largestPixels;
}

bool hasTooManyCells(double length)
{
    auto cells = 16.0 * std::ceil((length + 2.0) / 16.0) - 2.0;
    return !(cells <= largestGradientCells);
}

Vector<std::uint32_t> rampWordsOf(const Canvas::GradientRamp& ramp)
{
    auto words = Vector<std::uint32_t> {};
    auto cells = ramp.getCellCount();
    words.reserve(2 * (cells + 2));

    for (auto cell = -1; cell <= cells; ++cell)
    {
        auto colour = ramp.at(cell);
        words.add((std::uint32_t) colour.r | ((std::uint32_t) colour.g << 16));
        words.add((std::uint32_t) colour.b | ((std::uint32_t) colour.a << 16));
    }

    return words;
}

// The box a gradient's dither tile is laid out from.
Canvas::PixelBox tileBoxOf(const GradientPaint& paint)
{
    return paint.shadowBox.value_or(*paint.clipBox);
}

// Every pixel whose colour the kernels work out.
Canvas::PixelBox drawnBoxOf(const GradientPaint& paint, int width, int height)
{
    if (!paint.shadowBox)
        return *paint.clipBox;

    return Canvas::intersectBoxes(*paint.shadowBox, {0, 0, width, height});
}

void putTileColumns(Vector<std::uint32_t>& record, int tileLeft, int firstDrawn)
{
    auto first = std::max(tileLeft, firstDrawn);
    putWord(record, GradientRecord::originColumn, (std::uint32_t) first);
    putWord(record, GradientRecord::tileColumn, (std::uint32_t) (first - tileLeft));
}

GradientDraw
    casterOf(const GradientDraw& draw, int tileLeft, const Canvas::PixelBox& box)
{
    auto caster = draw;
    caster.rect = box;
    auto& record = caster.record;
    record[GradientRecord::flags] &= ~GradientRecord::clipBit;
    putWord(record, GradientRecord::alpha, 255u);
    putWord(record, GradientRecord::blend, blendNumber(Canvas::BlendMode::normal));
    putTileColumns(record, tileLeft, box.left);
    return caster;
}

GradientDraw drawOf(unsigned kind,
                    const Canvas::GradientRamp& ramp,
                    std::array<int, 2> tileOrigin,
                    Canvas::GradientExtent extent,
                    const GradientPaint& paint,
                    const Canvas::PixelBox& box)
{
    auto draw = GradientDraw {};
    draw.record.resize(gradientRecordWords, 0u);
    draw.ramp = rampWordsOf(ramp);
    draw.rect = box;
    draw.pixelCost =
        kind == linearKind ? GradientCost::linearPixel : GradientCost::radialPixel;

    auto flags = (extent.beforeStart ? GradientRecord::beforeStartBit : 0u)
                 | (extent.afterEnd ? GradientRecord::afterEndBit : 0u)
                 | (paint.clipped ? GradientRecord::clipBit : 0u);
    auto alpha = Canvas::premultiply(1.0, 1.0, 1.0, paint.globalAlpha).a;

    auto& record = draw.record;
    putWord(record, GradientRecord::kind, kind);
    putWord(record, GradientRecord::flags, flags);
    putWord(record, GradientRecord::cells, (std::uint32_t) ramp.getCellCount());
    putTileColumns(record, tileOrigin[0], box.left);
    putWord(record, GradientRecord::originRow, (std::uint32_t) tileOrigin[1]);
    putWord(record, GradientRecord::alpha, alpha);
    putWord(record, GradientRecord::blend, blendNumber(paint.mode));
    return draw;
}

void putLimits(Vector<std::uint32_t>& record,
               std::int64_t cells,
               int bits,
               std::int64_t tolerance)
{
    auto end = cells << bits;
    putWide(record, GradientRecord::lowLimit, -tolerance);
    putWide(record, GradientRecord::highLimit, end - tolerance);
    putWide(record, GradientRecord::lowSkip, -cells * tolerance);
    putWide(record, GradientRecord::highSkip, end - cells * tolerance);
}

void putAffine(Vector<std::uint32_t>& record,
               int at,
               const Canvas::RadialGradientCells::Affine& affine)
{
    putWide(record, at, affine.perColumn);
    putWide(record, at + 2, affine.perRow);
    putWide(record, at + 4, affine.atOrigin);
}

std::span<const std::uint32_t> constSpanOf(const Vector<std::uint32_t>& values)
{
    return {values.data(), (std::size_t) values.size()};
}

std::span<std::uint32_t> spanOf(Vector<std::uint32_t>& values)
{
    return {values.data(), (std::size_t) values.size()};
}

template <typename Kernel>
void setRange(Kernel& kernel,
              const GradientDraw& draw,
              const GradientRange& range,
              int width)
{
    kernel.firstPixel = (unsigned) range.first;
    kernel.pixelCount = (unsigned) (range.first + range.count);
    kernel.canvasWidth = (unsigned) width;
    kernel.rectLeft = (unsigned) draw.rect.left;
    kernel.rectTop = (unsigned) draw.rect.top;
    kernel.rectWidth = (unsigned) std::max(draw.rect.right - draw.rect.left, 1);
    kernel.record = 0u;
    kernel.clipBase = 0u;
    kernel.targetBase = 0u;
    kernel.targetWidth = (unsigned) width;
}

Vector<std::uint32_t> rampsOf(const GradientDraw& draw)
{
    auto ramps = gradientDitherWordsOf();

    for (auto word: draw.ramp)
        ramps.add(word);

    return ramps;
}

Vector<std::uint32_t> recordOf(const GradientDraw& draw)
{
    auto record = draw.record;
    record[GradientRecord::rampBase] = (std::uint32_t) gradientDitherWords;
    return record;
}

Vector<std::uint32_t> atLeastOneWord(const Vector<std::uint32_t>& words)
{
    if (words.empty())
        return {0u};

    return words;
}
} // namespace

PreparedGradient prepareLinearGradient(const Vector<Canvas::GradientStop>& stops,
                                       Canvas::Point start,
                                       Canvas::Point end,
                                       Canvas::GradientExtent extent,
                                       const Canvas::Transform& transform,
                                       const GradientPaint& paint,
                                       int width,
                                       int height)
{
    const auto& box = paint.clipBox;
    requireInside(box, width, height);

    if (!box || !Canvas::isDrawable(stops))
        return nothing();

    if (isTooLarge(width, height))
        return unsupported("bitmap over ComputeCanvas::largestPixels");

    auto length = Canvas::LinearField {start, end, transform}.length();

    if (!(length > 0.0) || !std::isfinite(length))
        return nothing();

    if (hasTooManyCells(length))
        return unsupported("linear gradient: more ramp cells than "
                           "largestGradientCells");

    auto plan = Canvas::planLinearGradient(
        stops, start, end, extent, transform, tileBoxOf(paint), height);

    if (!plan)
        return nothing();

    const auto& cells = plan->cells;
    auto drawn = drawnBoxOf(paint, width, height);
    auto reach = std::abs((double) cells.getAtOrigin())
                 + std::abs((double) cells.getPerColumn()) * (drawn.right - 1)
                 + std::abs((double) cells.getPerRow()) * (drawn.bottom - 1);

    if (!(reach < linearPositionLimit))
        return unsupported("linear gradient: positions beyond 2^61");

    auto prepared = PreparedGradient {};
    prepared.status = PreparedGradient::Status::draws;
    prepared.draw =
        drawOf(linearKind, plan->ramp, plan->tileOrigin, extent, paint, *box);

    auto& record = prepared.draw.record;
    putWord(record,
            GradientRecord::columnMode,
            cells.isConstantAlongRows() ? constantRowColumns : plainColumns);
    putLimits(record, plan->ramp.getCellCount(), linearBits, linearTolerance);
    putWide(record, GradientRecord::coefficients, cells.getPerColumn());
    putWide(record, GradientRecord::coefficients + 2, cells.getPerRow());
    putWide(record, GradientRecord::coefficients + 4, cells.getAtOrigin());

    if (paint.shadowBox)
        prepared.caster = casterOf(prepared.draw, plan->tileOrigin[0], drawn);

    return prepared;
}

PreparedGradient prepareRadialGradient(const Vector<Canvas::GradientStop>& stops,
                                       Canvas::Point startCentre,
                                       double startRadius,
                                       Canvas::Point endCentre,
                                       double endRadius,
                                       Canvas::GradientExtent extent,
                                       const Canvas::Transform& transform,
                                       const GradientPaint& paint,
                                       int width,
                                       int height)
{
    const auto& box = paint.clipBox;
    requireInside(box, width, height);

    if (!box || !Canvas::isDrawable(stops))
        return nothing();

    if (isTooLarge(width, height))
        return unsupported("bitmap over ComputeCanvas::largestPixels");

    auto field = Canvas::RadialField {
        startCentre, startRadius, endCentre, endRadius, transform};

    if (field.isEmpty())
        return nothing();

    if (hasTooManyCells(field.length()))
        return unsupported("radial gradient: more ramp cells than "
                           "largestGradientCells");

    auto plan = Canvas::planRadialGradient(stops,
                                           startCentre,
                                           startRadius,
                                           endCentre,
                                           endRadius,
                                           extent,
                                           transform,
                                           tileBoxOf(paint),
                                           width,
                                           height);

    if (!plan)
        return nothing();

    const auto& cells = plan->cells;

    if (cells.isEmpty())
        return unsupported("radial gradient: needs RadialField::at in doubles");

    auto drawn = drawnBoxOf(paint, width, height);
    auto columnMode = plainColumns;
    auto firstHalved = 0;
    auto lastHalved = -1;

    if (plan->halvesColumns)
    {
        columnMode = constantRowColumns;

        if (!plan->field.isSinglePoint())
        {
            auto gaps = false;

            for (auto row = drawn.top; row < drawn.bottom; ++row)
            {
                if (plan->field.isRowPastEndCircle(height - row - 0.5))
                    continue;

                if (lastHalved >= firstHalved && row != lastHalved + 1)
                    gaps = true;

                if (lastHalved < firstHalved)
                    firstHalved = row;

                lastHalved = row;
            }

            if (gaps)
                return unsupported("radial gradient: halved dither columns in "
                                   "rows that are not contiguous");

            if (lastHalved >= firstHalved)
                columnMode = halvedColumns;
        }
    }

    auto prepared = PreparedGradient {};
    prepared.status = PreparedGradient::Status::draws;
    prepared.draw =
        drawOf(radialKind, plan->ramp, plan->tileOrigin, extent, paint, *box);

    auto& record = prepared.draw.record;
    record[GradientRecord::flags] |=
        cells.isTouching() ? GradientRecord::touchingBit : 0u;
    putWord(record, GradientRecord::columnMode, columnMode);
    putWord(record, GradientRecord::halfFirstRow, (std::uint32_t) firstHalved);
    putWord(record, GradientRecord::halfLastRow, (std::uint32_t) lastHalved);
    putWord(
        record, GradientRecord::radiusSign, (std::uint32_t) cells.getRadiusSign());
    putLimits(record, plan->ramp.getCellCount(), radialBits, radialTolerance);
    putWide(record, GradientRecord::radiusLimit, cells.getRadiusLimit());

    auto at = GradientRecord::coefficients;

    for (const auto* affine: {&cells.getMiddle(),
                              &cells.getSpreadX(),
                              &cells.getSpreadY(),
                              &cells.getCross()})
    {
        putAffine(record, at, *affine);
        at += 6;
    }

    if (paint.shadowBox)
        prepared.caster = casterOf(prepared.draw, plan->tileOrigin[0], drawn);

    return prepared;
}

Vector<std::uint32_t> gradientDitherWordsOf()
{
    auto words = Vector<std::uint32_t> {};
    words.resize(gradientDitherWords, 0u);

    for (auto row = 0; row < 16; ++row)
        for (auto column = 0; column < 16; ++column)
        {
            auto index = row * 16 + column;
            words[index / 4] |= (std::uint32_t) Canvas::ditherRank(column, row)
                                << (8 * (index % 4));
        }

    return words;
}

Vector<GradientRange> planGradientSubmissions(const GradientDraw& draw,
                                              const CoverageLimits& limits)
{
    auto pixels = (std::int64_t) (draw.rect.right - draw.rect.left)
                  * (draw.rect.bottom - draw.rect.top);
    auto perSubmission =
        std::max<std::int64_t>(limits.submissionFuel / draw.pixelCost, 1);
    auto ranges = Vector<GradientRange> {};

    for (auto first = std::int64_t {0}; first < pixels; first += perSubmission)
        ranges.add({first, std::min(perSubmission, pixels - first)});

    return ranges;
}

GradientArithmetic GradientKernelBase::defineArithmetic()
{
    auto word = [&](unsigned value) { return unsignedInteger(value); };
    auto bit = [](const Bool& condition) { return select(condition, 1u, 0u); };

    auto lessUnsigned = [](const UInt2& a, const UInt2& b)
    { return a.y() < b.y() || (a.y() == b.y() && a.x() < b.x()); };

    auto arithmetic = GradientArithmetic {};

    arithmetic.negate64 = function<UInt2(UInt2)>(
        "gradientNegate64",
        [&](UInt2 v)
        {
            auto low = ~v.x() + 1u;
            return uint2(low, ~v.y() + select(low == 0u, 1u, 0u));
        });

    arithmetic.add64 = function<UInt2(UInt2, UInt2)>(
        "gradientAdd64",
        [&](UInt2 a, UInt2 b)
        {
            auto low = a.x() + b.x();
            return uint2(low, a.y() + b.y() + select(low < a.x(), 1u, 0u));
        });

    arithmetic.subtract64 = function<UInt2(UInt2, UInt2)>(
        "gradientSubtract64",
        [&](UInt2 a, UInt2 b)
        {
            return uint2(a.x() - b.x(),
                         a.y() - b.y() - select(a.x() < b.x(), 1u, 0u));
        });

    auto negate64 = arithmetic.negate64;
    auto add64 = arithmetic.add64;
    auto subtract64 = arithmetic.subtract64;

    auto abs64 = [&](const UInt2& v)
    { return select(toInt(v.y()) < 0, negate64(v), v); };

    arithmetic.multiply32 = function<UInt2(UInt, UInt)>(
        "gradientMultiply32",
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

    auto multiply32 = arithmetic.multiply32;

    arithmetic.multiplyBy = function<UInt2(UInt2, UInt)>(
        "gradientMultiplyBy",
        [&](UInt2 a, UInt b)
        {
            auto low = var(multiply32(a.x(), b));
            return uint2(low.get().x(), low.get().y() + a.y() * b);
        });

    auto multiplyBy = arithmetic.multiplyBy;

    arithmetic.affine = function<UInt2(UInt4, UInt2, UInt, UInt)>(
        "gradientAffine",
        [&](UInt4 slopes, UInt2 atOrigin, UInt x, UInt row)
        {
            auto sum = var(add64(multiplyBy(uint2(slopes.x(), slopes.y()), x),
                                 multiplyBy(uint2(slopes.z(), slopes.w()), row)));
            sum = add64(add64(sum.get(), atOrigin), uint2(word(1u << 15), 0u));
            auto high = sum.get().y();
            auto signs = select(toInt(high) < 0, 0xffff0000u, 0u);
            return uint2((sum.get().x() >> 16u) | (high << 16u),
                         (high >> 16u) | signs);
        });

    arithmetic.add128 = function<UInt4(UInt4, UInt4)>(
        "gradientAdd128",
        [&](UInt4 a, UInt4 b)
        {
            auto w0 = var(a.x() + b.x());
            auto c0 = var(bit(w0.get() < a.x()));
            auto s1 = var(a.y() + b.y());
            auto w1 = var(s1.get() + c0.get());
            auto c1 = var(bit(s1.get() < a.y() || w1.get() < s1.get()));
            auto s2 = var(a.z() + b.z());
            auto w2 = var(s2.get() + c1.get());
            auto c2 = var(bit(s2.get() < a.z() || w2.get() < s2.get()));
            return uint4(w0.get(), w1.get(), w2.get(), a.w() + b.w() + c2.get());
        });

    arithmetic.subtract128 = function<UInt4(UInt4, UInt4)>(
        "gradientSubtract128",
        [&](UInt4 a, UInt4 b)
        {
            auto b0 = var(bit(a.x() < b.x()));
            auto d1 = var(a.y() - b.y());
            auto b1 = var(bit(a.y() < b.y() || d1.get() < b0.get()));
            auto d2 = var(a.z() - b.z());
            auto b2 = var(bit(a.z() < b.z() || d2.get() < b1.get()));
            return uint4(a.x() - b.x(),
                         d1.get() - b0.get(),
                         d2.get() - b1.get(),
                         a.w() - b.w() - b2.get());
        });

    auto add128 = arithmetic.add128;

    arithmetic.square = function<UInt4(UInt2)>(
        "gradientSquare",
        [&](UInt2 v)
        {
            auto size = var(abs64(v));
            auto low = var(multiply32(size.get().x(), size.get().x()));
            auto middle = var(multiply32(size.get().x(), size.get().y()));
            auto high = var(multiply32(size.get().y(), size.get().y()));
            auto twice = uint4(0u,
                               middle.get().x() << 1u,
                               (middle.get().y() << 1u) | (middle.get().x() >> 31u),
                               middle.get().y() >> 31u);
            return add128(add128(uint4(low.get().x(), low.get().y(), 0u, 0u), twice),
                          uint4(0u, 0u, high.get().x(), high.get().y()));
        });

    arithmetic.squareRoot = function<UInt2(UInt4)>(
        "gradientSquareRoot",
        [&](UInt4 value)
        {
            auto root = var(uint2(word(0u), 0u));
            auto rest = var(uint2(word(0u), 0u));
            auto step = var(word(48u));

            loop(step.get() > 0u,
                 [&]
                 {
                     step -= 1u;
                     auto at = var(step.get() >> 4u);
                     auto source =
                         var(select(at.get() == 0u,
                                    value.x(),
                                    select(at.get() == 1u, value.y(), value.z())));
                     auto pair =
                         var((source.get() >> ((step.get() & 15u) * 2u)) & 3u);
                     auto r = rest.get();
                     rest = uint2((r.x() << 2u) | pair.get(),
                                  (r.y() << 2u) | (r.x() >> 30u));
                     auto o = root.get();
                     auto trial = var(
                         uint2((o.x() << 2u) | 1u, (o.y() << 2u) | (o.x() >> 30u)));
                     auto take = var(!lessUnsigned(rest.get(), trial.get()));
                     rest = select(take.get(),
                                   subtract64(rest.get(), trial.get()),
                                   rest.get());
                     root = uint2((o.x() << 1u) | bit(take.get()),
                                  (o.y() << 1u) | (o.x() >> 31u));
                 });

            return select(lessUnsigned(root.get(), rest.get()),
                          add64(root.get(), uint2(word(1u), 0u)),
                          root.get());
        });

    arithmetic.quotient = function<UInt2(UInt4, UInt2)>(
        "gradientQuotient",
        [&](UInt4 value, UInt2 divisor)
        {
            auto limit = uint2(word(0u), 1u << 15);
            auto rest = var(
                uint2((value.y() >> 15u) | (value.z() << 17u), value.z() >> 15u));
            auto overflows = var(!lessUnsigned(rest.get(), divisor));
            auto quotient = var(uint2(word(0u), 0u));
            auto step = var(word(47u));

            loop(step.get() > 0u,
                 [&]
                 {
                     step -= 1u;
                     auto source =
                         var(select(step.get() < 32u, value.x(), value.y()));
                     auto next = var((source.get() >> (step.get() & 31u)) & 1u);
                     auto r = rest.get();
                     rest = uint2((r.x() << 1u) | next.get(),
                                  (r.y() << 1u) | (r.x() >> 31u));
                     auto take = var(!lessUnsigned(rest.get(), divisor));
                     rest = select(
                         take.get(), subtract64(rest.get(), divisor), rest.get());
                     auto q = quotient.get();
                     quotient = uint2((q.x() << 1u) | bit(take.get()),
                                      (q.y() << 1u) | (q.x() >> 31u));
                 });

            auto r = rest.get();
            auto twice = var(uint2(r.x() << 1u, (r.y() << 1u) | (r.x() >> 31u)));
            auto rounded = var(select(!lessUnsigned(twice.get(), divisor),
                                      add64(quotient.get(), uint2(word(1u), 0u)),
                                      quotient.get()));
            rounded =
                select(lessUnsigned(limit, rounded.get()), limit, rounded.get());
            return select(overflows.get(), limit, rounded.get());
        });

    arithmetic.truncatedDivide = function<UInt2(UInt2, UInt)>(
        "gradientTruncatedDivide",
        [&](UInt2 dividend, UInt divisor)
        {
            auto size = var(abs64(dividend));
            auto high = var(size.get().y() / divisor);
            auto rest = var(size.get().y() % divisor);
            auto low = var(word(0u));
            auto step = var(word(32u));

            loop(step.get() > 0u,
                 [&]
                 {
                     step -= 1u;
                     auto shifted = var((rest.get() << 1u)
                                        | ((size.get().x() >> step.get()) & 1u));
                     auto take = var(shifted.get() >= divisor);
                     rest =
                         select(take.get(), shifted.get() - divisor, shifted.get());
                     low = low.get() | select(take.get(), 1u << step.get(), 0u);
                 });

            auto quotient = uint2(low.get(), high.get());
            return select(toInt(dividend.y()) < 0, negate64(quotient), quotient);
        });

    return arithmetic;
}

void GradientPixelKernel::definePixel(
    const std::function<UInt(const Pixels& pixels, const UInt& alpha)>& blend)
{
    auto maths = defineArithmetic();
    auto word = [&](unsigned value) { return unsignedInteger(value); };
    auto bit = [](const Bool& condition) { return select(condition, 1u, 0u); };

    auto isNegative = [](const UInt2& v) { return toInt(v.y()) < 0; };

    auto lessSigned = [](const UInt2& a, const UInt2& b)
    { return toInt(a.y()) < toInt(b.y()) || (a.y() == b.y() && a.x() < b.x()); };

    auto finished = [&] { returnEarly(); };
    auto thread = var(threadId() + firstPixel);
    ifThen(thread.get() >= pixelCount, finished);

    // A thread past the range takes its first pixel, so every index stays inside
    // the buffers even where a load is moved ahead of the return.
    auto index = var(select(thread.get() < pixelCount, thread.get(), firstPixel));
    auto x = var(rectLeft + index.get() % rectWidth);
    auto row = var(rectTop + index.get() / rectWidth);
    auto pixel = var(row.get() * canvasWidth + x.get());

    auto field = [&](int at) { return records[record + word((unsigned) at)]; };
    auto wide = [&](int at) { return uint2(field(at), field(at + 1)); };

    auto kind = var(field(GradientRecord::kind));
    auto flags = var(field(GradientRecord::flags));
    auto cells = var(field(GradientRecord::cells));
    auto hasFlag = [&](unsigned flag) { return (flags.get() & flag) != 0u; };
    auto clipped = var(hasFlag(GradientRecord::clipBit));
    auto coverage =
        var(select(clipped.get(),
                   clip[select(clipped.get(), clipBase + pixel.get(), 0u)],
                   255u));
    ifThen(coverage.get() == 0u, finished);

    auto position = var(uint2(word(0u), 0u));
    auto found = var(word(0u));

    auto linearPosition = [&]
    {
        auto at = GradientRecord::coefficients;
        auto sum = var(maths.multiplyBy(wide(at), x.get()));
        sum = maths.add64(sum.get(), maths.multiplyBy(wide(at + 2), row.get()));
        position = maths.add64(sum.get(), wide(at + 4));
        found = word(1u);
    };

    auto radialPosition = [&]
    {
        auto affine = [&](int at)
        {
            auto slopes =
                uint4(field(at), field(at + 1), field(at + 2), field(at + 3));
            return maths.affine(slopes, wide(at + 4), x.get(), row.get());
        };

        auto at = GradientRecord::coefficients;
        auto middle = var(affine(at));
        auto spreadX = var(affine(at + 6));
        auto spreadY = var(affine(at + 12));
        auto cross = var(affine(at + 18));
        auto sum = var(
            maths.add128(maths.square(spreadX.get()), maths.square(spreadY.get())));
        auto squared = var(maths.square(cross.get()));
        auto s = sum.get();
        auto q = squared.get();
        auto negative = var(
            s.w() < q.w()
            || (s.w() == q.w()
                && (s.z() < q.z()
                    || (s.z() == q.z()
                        && (s.y() < q.y() || (s.y() == q.y() && s.x() < q.x()))))));
        auto sides = var(select(
            negative.get(), maths.subtract128(q, s), maths.subtract128(s, q)));
        auto first = var(uint2(word(0u), 0u));
        auto second = var(uint2(word(0u), 0u));
        auto count = var(word(0u));

        auto touching = [&]
        {
            auto d = sides.get();
            auto b = middle.get();
            auto zeroSides =
                d.x() == 0u && d.y() == 0u && d.z() == 0u && d.w() == 0u;
            auto zeroMiddle = b.x() == 0u && b.y() == 0u;
            auto size = var(uint2(word(0u), 1u << 15));

            ifThen(!zeroMiddle,
                   [&]
                   {
                       size = maths.quotient(
                           d, select(isNegative(b), maths.negate64(b), b));
                   });

            first = select(negative.get() != isNegative(b),
                           maths.negate64(size.get()),
                           size.get());
            count = select(zeroMiddle && zeroSides, 0u, 1u);
        };

        auto apart = [&]
        {
            auto root = var(maths.squareRoot(sides.get()));
            first = maths.add64(middle.get(), root.get());
            second = maths.subtract64(middle.get(), root.get());
            count = select(negative.get(), 0u, 2u);
        };

        ifThen(hasFlag(GradientRecord::touchingBit), touching, apart);

        auto radiusSign = var(toInt(field(GradientRecord::radiusSign)));
        auto radiusLimit = wide(GradientRecord::radiusLimit);
        auto lowSkip = wide(GradientRecord::lowSkip);
        auto highSkip = wide(GradientRecord::highSkip);
        auto before = var(hasFlag(GradientRecord::beforeStartBit));
        auto after = var(hasFlag(GradientRecord::afterEndBit));
        auto zero = toInt(word(0u));

        auto passes = [&](const UInt2& p)
        {
            auto belowRadius =
                (radiusSign.get() > zero && lessSigned(p, radiusLimit))
                || (radiusSign.get() < zero && lessSigned(radiusLimit, p));
            return !belowRadius && (before.get() || !lessSigned(p, lowSkip))
                   && (after.get() || lessSigned(p, highSkip));
        };

        auto takesFirst = var(count.get() >= 1u && passes(first.get()));
        auto takesSecond =
            var(!takesFirst.get() && count.get() >= 2u && passes(second.get()));
        position = select(takesFirst.get(), first.get(), second.get());
        found = bit(takesFirst.get() || takesSecond.get());
    };

    ifThen(kind.get() == linearKind, linearPosition);
    ifThen(kind.get() == radialKind, radialPosition);
    ifThen(found.get() == 0u, finished);

    auto p = position.get();
    auto isBefore = var(lessSigned(p, wide(GradientRecord::lowLimit)));
    auto isAfter =
        var(!isBefore.get() && !lessSigned(p, wide(GradientRecord::highLimit)));
    ifThen(isBefore.get() && !hasFlag(GradientRecord::beforeStartBit), finished);
    ifThen(isAfter.get() && !hasFlag(GradientRecord::afterEndBit), finished);

    // The ramp entry: 0 is the colour at t = 0, cells + 1 the colour at t = 1.
    auto entry = var(select(isAfter.get(), cells.get() + 1u, 0u));

    auto inside = [&]
    {
        auto shrunk =
            var(maths.subtract64(p, maths.truncatedDivide(p, cells.get() * 256u)));
        auto linear = kind.get() == linearKind;
        auto biased = var(
            maths.subtract64(shrunk.get(), uint2(select(linear, 4096u, 17u), 0u)));
        auto v = biased.get();
        auto cell = select(linear, v.y(), (v.x() >> 24u) | (v.y() << 8u));
        entry = select(isNegative(v), 0u, cell + 1u);
        entry = min(entry.get(), cells.get() + 1u);
    };

    ifThen(!isBefore.get() && !isAfter.get(), inside);

    auto rampAt = var(field(GradientRecord::rampBase) + 2u * entry.get());
    auto low = var(ramps[rampAt.get()]);
    auto high = var(ramps[rampAt.get() + 1u]);

    auto cx = var(x.get() - field(GradientRecord::originColumn));
    auto cy = var(row.get() - field(GradientRecord::originRow));
    auto columns = var(field(GradientRecord::columnMode));
    auto constantRows = var((cx.get() >> 2u) + (((cx.get() & 3u) + 1u) >> 1u));
    auto halved = var((cx.get() + 1u) >> 1u);
    auto inHalfRows = var(row.get() >= field(GradientRecord::halfFirstRow)
                          && row.get() <= field(GradientRecord::halfLastRow));
    auto column =
        var(select(columns.get() == plainColumns,
                   cx.get(),
                   select(columns.get() == halvedColumns && inHalfRows.get(),
                          halved.get(),
                          constantRows.get())));
    auto tileColumn = var(column.get() + field(GradientRecord::tileColumn));
    auto tile = var((cy.get() & 15u) * 16u + (tileColumn.get() & 15u));
    auto rank = var((ramps[tile.get() >> 2u] >> ((tile.get() & 3u) * 8u)) & 255u);

    auto alpha = var(field(GradientRecord::alpha));
    auto mode = var(field(GradientRecord::blend));
    auto targetPixel = var(targetBase + row.get() * targetWidth + x.get());
    auto destination = var(target[targetPixel.get()]);
    auto source = var(word(0u));

    for (auto shift: {0u, 8u, 16u, 24u})
    {
        auto words = shift < 16u ? low.get() : high.get();
        auto level = shift % 16u == 0u ? words & 0xffffu : words >> 16u;
        auto dithered = var((level + 255u - rank.get()) >> 8u);
        source = source.get() | (dithered.get() << shift);
    }

    auto pixels =
        Pixels {destination.get(), source.get(), coverage.get(), mode.get()};
    write(target, targetPixel.get(), blend(pixels, alpha.get()));
}

GradientKernel::GradientKernel()
{
    compile();
}

void GradientKernel::define()
{
    auto blend = [&](const Pixels& pixels, const UInt& alpha)
    { return basicShadingBlend(pixels, alpha); };
    definePixel(blend);
}

AdvancedGradientKernel::AdvancedGradientKernel()
{
    compile();
}

void AdvancedGradientKernel::define()
{
    auto blend = [&](const Pixels& pixels, const UInt& alpha)
    { return advancedShadingBlend(pixels, alpha); };
    definePixel(blend);
}

GradientArithmeticKernel::GradientArithmeticKernel()
{
    compile();
}

void GradientArithmeticKernel::define()
{
    auto maths = defineArithmetic();
    auto word = [&](unsigned value) { return unsignedInteger(value); };
    auto i = var(threadId());
    ifThen(i.get() >= count, [&] { returnEarly(); });

    auto in = var(i.get() * 8u);
    auto operand = [&](unsigned k) { return operands[in.get() + k]; };
    auto pair = [&](unsigned k) { return uint2(operand(k), operand(k + 1u)); };
    auto result = var(uint4(word(0u), 0u, 0u, 0u));

    auto toResult = [&](const UInt2& v) { result = uint4(v.x(), v.y(), 0u, 0u); };

    ifThen(operation == affineOperation,
           [&]
           {
               auto slopes =
                   uint4(operand(0u), operand(1u), operand(2u), operand(3u));
               toResult(maths.affine(slopes, pair(4u), operand(6u), operand(7u)));
           });

    ifThen(operation == sidesOperation,
           [&]
           {
               auto sum =
                   var(maths.add128(maths.square(pair(0u)), maths.square(pair(2u))));
               auto squared = var(maths.square(pair(4u)));
               auto s = sum.get();
               auto q = squared.get();
               auto negative =
                   var(s.z() < q.z()
                       || (s.z() == q.z()
                           && (s.y() < q.y() || (s.y() == q.y() && s.x() < q.x()))));
               auto d = var(select(negative.get(),
                                   maths.subtract128(q, s),
                                   maths.subtract128(s, q)));
               result = uint4(d.get().x(),
                              d.get().y(),
                              d.get().z(),
                              select(negative.get(), 1u, 0u));
           });

    auto value = [&] { return uint4(operand(0u), operand(1u), operand(2u), 0u); };

    ifThen(operation == squareRootOperation,
           [&] { toResult(maths.squareRoot(value())); });

    ifThen(operation == quotientOperation,
           [&] { toResult(maths.quotient(value(), pair(3u))); });

    ifThen(operation == divideOperation,
           [&] { toResult(maths.truncatedDivide(pair(0u), operand(2u))); });

    auto out = var(i.get() * 4u);
    write(results, out.get(), result.get().x());
    write(results, out.get() + 1u, result.get().y());
    write(results, out.get() + 2u, result.get().z());
    write(results, out.get() + 3u, result.get().w());
}

struct GradientRenderer::Engine
{
    virtual ~Engine() = default;

    // Draws every range, one submission each; returns their seconds.
    virtual double draw(const GradientDraw& draw,
                        const Vector<GradientRange>& ranges,
                        Vector<std::uint32_t>& target,
                        const Vector<std::uint32_t>& clip,
                        int width) = 0;
};

namespace
{
bool hasBasicBlend(const GradientDraw& draw)
{
    return isBasicBlend((Canvas::BlendMode) draw.record[GradientRecord::blend]);
}

class GradientExecutorEngine final : public GradientRenderer::Engine
{
public:
    double draw(const GradientDraw& draw,
                const Vector<GradientRange>& ranges,
                Vector<std::uint32_t>& target,
                const Vector<std::uint32_t>& clip,
                int width) override
    {
        if (hasBasicBlend(draw))
            return drawWith(basic, draw, ranges, target, clip, width);

        if (!advanced)
            advanced = std::make_unique<Painter<AdvancedGradientKernel>>();

        return drawWith(*advanced, draw, ranges, target, clip, width);
    }

private:
    template <typename Kernel>
    struct Painter
    {
        Kernel kernel;
        CpuCompute::Executor executor {kernel};
    };

    template <typename Kernel>
    static double drawWith(Painter<Kernel>& painter,
                           const GradientDraw& draw,
                           const Vector<GradientRange>& ranges,
                           Vector<std::uint32_t>& target,
                           const Vector<std::uint32_t>& clip,
                           int width)
    {
        auto& kernel = painter.kernel;
        auto records = recordOf(draw);
        auto ramps = rampsOf(draw);
        auto clipWords = atLeastOneWord(clip);
        auto started = std::chrono::steady_clock::now();

        auto bindings = CpuCompute::Bindings {};
        bindings.set(kernel.records, constSpanOf(records));
        bindings.set(kernel.ramps, constSpanOf(ramps));
        bindings.set(kernel.clip, constSpanOf(clipWords));
        bindings.set(kernel.target, spanOf(target));

        for (const auto& range: ranges)
        {
            setRange(kernel, draw, range, width);
            painter.executor.dispatch(bindings, (int) range.count);
        }

        return secondsSince(started);
    }

    Painter<GradientKernel> basic;
    std::unique_ptr<Painter<AdvancedGradientKernel>> advanced;
};

class GradientDeviceEngine final : public GradientRenderer::Engine
{
public:
    GradientDeviceEngine()
        : device(Device::shared())
    {
        basic.prepare(device);
    }

    double draw(const GradientDraw& draw,
                const Vector<GradientRange>& ranges,
                Vector<std::uint32_t>& target,
                const Vector<std::uint32_t>& clip,
                int width) override
    {
        if (hasBasicBlend(draw))
            return drawWith(basic, draw, ranges, target, clip, width);

        if (!advanced)
            advanced.emplace().prepare(device);

        return drawWith(*advanced, draw, ranges, target, clip, width);
    }

private:
    template <typename Kernel>
    double drawWith(Kernel& kernel,
                    const GradientDraw& draw,
                    const Vector<GradientRange>& ranges,
                    Vector<std::uint32_t>& target,
                    const Vector<std::uint32_t>& clip,
                    int width)
    {
        auto upload = [&](const Vector<std::uint32_t>& words)
        {
            auto filled = atLeastOneWord(words);
            auto buffer = device.makeBuffer(4 * filled.size());
            buffer.update(filled.data(), 4 * filled.size());
            return buffer;
        };

        auto records = upload(recordOf(draw));
        auto ramps = upload(rampsOf(draw));
        auto clipBuffer = upload(clip);
        auto targetBuffer = upload(target);
        auto seconds = 0.0;

        for (const auto& range: ranges)
        {
            auto started = std::chrono::steady_clock::now();
            auto commands = device.makeCommandBuffer();

            {
                auto pass = commands.beginCompute("gradient");
                kernel.records = records;
                kernel.ramps = ramps;
                kernel.clip = clipBuffer;
                kernel.target = targetBuffer;
                setRange(kernel, draw, range, width);
                pass.dispatch(kernel, (int) range.count);
            }

            commands.commit();
            seconds += secondsSince(started);
        }

        targetBuffer.read(target.data(), 4 * target.size());
        return seconds;
    }

    Device& device;
    GradientKernel basic;
    std::optional<AdvancedGradientKernel> advanced;
};
} // namespace

GradientRenderer::GradientRenderer(Backend backend, CoverageLimits limitsToUse)
    : limits(limitsToUse)
{
    if (backend == Backend::device)
        engine = std::make_unique<GradientDeviceEngine>();
    else
        engine = std::make_unique<GradientExecutorEngine>();
}

GradientRenderer::~GradientRenderer() = default;

void GradientRenderer::draw(const GradientDraw& draw,
                            Vector<std::uint32_t>& target,
                            const Vector<std::uint32_t>& clip,
                            int width,
                            int height)
{
    if ((std::int64_t) target.size() != (std::int64_t) width * height)
        throw std::logic_error("eacp-canvas-gpu: gradient target size");

    auto ranges = planGradientSubmissions(draw, limits);
    submissionSeconds += engine->draw(draw, ranges, target, clip, width);
    submissionCount += (int) ranges.size();
}

Vector<std::uint32_t> runGradientArithmetic(Backend backend,
                                            unsigned operation,
                                            const Vector<std::uint32_t>& operands)
{
    auto kernel = GradientArithmeticKernel {};
    auto cases = (int) (operands.size() / 8);
    auto results = Vector<std::uint32_t> {};
    results.resize(std::max(4 * cases, 1), 0u);
    auto input = atLeastOneWord(operands);

    kernel.operation = operation;
    kernel.count = (unsigned) cases;

    if (backend == Backend::executor)
    {
        auto executor = CpuCompute::Executor {kernel};
        auto bindings = CpuCompute::Bindings {};
        bindings.set(kernel.operands, constSpanOf(input));
        bindings.set(kernel.results, spanOf(results));
        executor.dispatch(bindings, cases);
    }
    else
    {
        auto& device = Device::shared();
        kernel.prepare(device);
        auto operandBuffer = device.makeBuffer(4 * input.size());
        operandBuffer.update(input.data(), 4 * input.size());
        auto resultBuffer = device.makeBuffer(4 * results.size());
        auto commands = device.makeCommandBuffer();

        {
            auto pass = commands.beginCompute("gradient arithmetic");
            kernel.operands = operandBuffer;
            kernel.results = resultBuffer;
            pass.dispatch(kernel, cases);
        }

        commands.commit();
        resultBuffer.read(results.data(), 4 * results.size());
    }

    results.resize(4 * cases);
    return results;
}
} // namespace eacp::CanvasGPU
