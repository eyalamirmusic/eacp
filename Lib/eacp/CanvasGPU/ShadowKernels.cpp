#include "ShadowKernels.h"

#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <algorithm>
#include <span>

namespace eacp::CanvasGPU
{
using namespace GPU;
using Canvas::Mask;
using Canvas::PixelBox;
using Canvas::ShadowShift;

namespace
{
// Added to columns and rows, so that places off the canvas stay unsigned.
constexpr auto placeBias = std::uint32_t {1} << 28;

constexpr auto tapsPerFuel = 4;

std::uint32_t placeOf(int columnOrRow)
{
    return placeBias + (std::uint32_t) columnOrRow;
}

PixelBox movedBox(const PixelBox& box, int right, int down)
{
    return {box.left + right, box.top + down, box.right + right, box.bottom + down};
}
} // namespace

std::int64_t BlurPass::threadCost(const CoverageLimits& limits) const
{
    auto taps = 2 * (std::int64_t) reach + 1;
    return std::min(1 + taps / tapsPerFuel, limits.submissionFuel);
}

void BlurPass::moveCoverage(std::uint32_t words)
{
    outputBase += words;

    if (alongColumns)
        sourceBase += words;
}

std::optional<ShadowPlan> planShadow(const CasterPixels& caster,
                                     const ShadowShift& shift,
                                     const Vector<int>& weights,
                                     const PixelBox& landing)
{
    const auto& ink = caster.ink;

    if (weights.empty() || ink == PixelBox {})
        return std::nullopt;

    auto reach = weights.size() - 1;
    auto reached = PixelBox {
        ink.left - reach, ink.top - reach, ink.right + reach, ink.bottom + reach};
    auto plan = ShadowPlan {};
    plan.lit =
        Canvas::intersectBoxes(movedBox(reached, shift.right, -shift.up), landing);

    if (plan.lit == PixelBox {})
        return std::nullopt;

    auto output = movedBox(plan.lit, -shift.right, shift.up);
    auto top = std::max(ink.top, output.top - reach);
    auto bottom = std::min(ink.bottom, output.bottom + reach);
    auto width = (std::uint32_t) (output.right - output.left);

    auto& rows = plan.rows;
    rows.width = width;
    rows.count = (std::int64_t) width * (bottom - top);
    rows.reach = (std::uint32_t) reach;
    rows.centre = placeOf(output.left);
    rows.sourceStart = placeOf(ink.left);
    rows.sourceEnd = placeOf(ink.right);
    rows.sourceBase = caster.base + (std::uint32_t) top * caster.width - placeBias;
    rows.lineStep = caster.width;
    rows.sourceShift = caster.shift;
    plan.coverageWords = rows.count;

    if (reach == 0)
        return plan;

    auto columns = BlurPass {};
    columns.alongColumns = true;
    columns.width = width;
    columns.count = (std::int64_t) width * (output.bottom - output.top);
    columns.outputBase = (std::uint32_t) rows.count;
    columns.reach = (std::uint32_t) reach;
    columns.centre = placeOf(output.top);
    columns.sourceStart = placeOf(top);
    columns.sourceEnd = placeOf(bottom);
    columns.sourceBase = 0u - placeOf(top) * width;
    columns.alongStep = width;

    plan.columns = columns;
    plan.coverageBase = columns.outputBase;
    plan.coverageWords += columns.count;
    return plan;
}

void BlurKernelBase::setPass(const BlurPass& pass,
                             std::int64_t first,
                             std::int64_t end)
{
    firstPixel = (unsigned) first;
    pixelCount = (unsigned) end;
    width = pass.width;
    outputBase = pass.outputBase;
    reach = pass.reach;
    weightBase = pass.weightBase;
    centre = pass.centre;
    sourceStart = pass.sourceStart;
    sourceEnd = pass.sourceEnd;
    sourceBase = pass.sourceBase;
    alongStep = pass.alongStep;
    lineStep = pass.lineStep;
    sourceShift = pass.sourceShift;
}

void BlurKernelBase::defineBlur(bool alongColumns, const Read& read)
{
    auto thread = var(threadId() + firstPixel);

    auto blurPixel = [&]
    {
        auto column = var(thread.get() % width);
        auto row = var(thread.get() / width);
        auto along = alongColumns ? row.get() : column.get();
        auto line = alongColumns ? column.get() : row.get();
        auto middle = var(centre + along);
        auto from = var(middle.get() - reach);
        auto to = var(middle.get() + reach + 1u);
        ifThen(from.get() < sourceStart, [&] { from = sourceStart; });
        ifThen(to.get() > sourceEnd, [&] { to = sourceEnd; });
        auto word = var(sourceBase + from.get() * alongStep + line * lineStep);
        auto sum = var(unsignedInteger(8192u));

        auto addWeighted = [&]
        {
            auto distance = var(select(from.get() < middle.get(),
                                       middle.get() - from.get(),
                                       from.get() - middle.get()));
            auto value = var((read(word.get()) >> sourceShift) & 255u);
            sum = sum.get() + value.get() * weights[weightBase + distance.get()];
            word = word.get() + alongStep;
            from = from.get() + 1u;
        };
        loop(from.get() < to.get(), addWeighted);
        write(coverage, outputBase + thread.get(), sum.get() >> 14u);
    };
    ifThen(thread.get() < pixelCount, blurPixel);
}

RowBlurKernel::RowBlurKernel()
{
    compile();
}

void RowBlurKernel::define()
{
    auto readSource = [&](const UInt& word) -> UInt { return source[word]; };
    defineBlur(false, readSource);
}

ColumnBlurKernel::ColumnBlurKernel()
{
    compile();
}

void ColumnBlurKernel::define()
{
    auto readRows = [&](const UInt& word) -> UInt { return coverage[word]; };
    defineBlur(true, readRows);
}

namespace
{
Vector<std::uint32_t> wordsOf(const auto& values)
{
    auto words = Vector<std::uint32_t> {};

    for (auto value: values)
        words.add((std::uint32_t) value);

    return words;
}

std::span<const std::uint32_t> readOnly(const Vector<std::uint32_t>& words)
{
    return {words.data(), (std::size_t) words.size()};
}

std::span<std::uint32_t> writable(Vector<std::uint32_t>& words)
{
    return {words.data(), (std::size_t) words.size()};
}

void blurOnExecutor(const ShadowPlan& plan,
                    const Vector<std::uint32_t>& weights,
                    const Vector<std::uint32_t>& source,
                    Vector<std::uint32_t>& coverage)
{
    auto run = [&](auto& kernel, const BlurPass& pass, auto&& bindSource)
    {
        auto executor = CpuCompute::Executor {kernel};
        auto bindings = CpuCompute::Bindings {};
        bindings.set(kernel.weights, readOnly(weights));
        bindings.set(kernel.coverage, writable(coverage));
        bindSource(bindings);
        kernel.setPass(pass, 0, pass.count);
        executor.dispatch(bindings, (int) pass.count);
    };

    auto rows = RowBlurKernel {};
    auto fromCaster = [&](CpuCompute::Bindings& bindings)
    { bindings.set(rows.source, readOnly(source)); };
    run(rows, plan.rows, fromCaster);

    if (!plan.columns)
        return;

    auto columns = ColumnBlurKernel {};
    auto fromRows = [](CpuCompute::Bindings&) {};
    run(columns, *plan.columns, fromRows);
}

void blurOnDevice(const ShadowPlan& plan,
                  const Vector<std::uint32_t>& weights,
                  const Vector<std::uint32_t>& source,
                  Vector<std::uint32_t>& coverage)
{
    auto& device = Device::shared();
    auto bufferOf = [&](const Vector<std::uint32_t>& words)
    {
        auto buffer = device.makeBuffer(4 * words.size());
        buffer.update(words.data(), 4 * words.size());
        return buffer;
    };

    auto weightBuffer = bufferOf(weights);
    auto sourceBuffer = bufferOf(source);
    auto coverageBuffer = bufferOf(coverage);
    auto rows = RowBlurKernel {};
    auto columns = ColumnBlurKernel {};
    rows.prepare(device);
    columns.prepare(device);

    auto commands = device.makeCommandBuffer();

    {
        auto pass = commands.beginCompute("shadow");
        rows.weights = weightBuffer;
        rows.coverage = coverageBuffer;
        rows.source = sourceBuffer;
        rows.setPass(plan.rows, 0, plan.rows.count);
        pass.dispatch(rows, (int) plan.rows.count);

        if (plan.columns)
        {
            columns.weights = weightBuffer;
            columns.coverage = coverageBuffer;
            columns.setPass(*plan.columns, 0, plan.columns->count);
            pass.dispatch(columns, (int) plan.columns->count);
        }
    }

    commands.commit();
    coverageBuffer.read(coverage.data(), 4 * coverage.size());
}
} // namespace

Mask runShadow(Backend backend,
               const Mask& caster,
               const PixelBox& casterBox,
               const ShadowShift& shift,
               const Vector<int>& weights,
               const PixelBox& landing,
               const PixelBox& frame)
{
    auto shadow = Mask {frame.right - frame.left, frame.bottom - frame.top};
    auto width = (std::uint32_t) caster.width;
    auto corner =
        (std::uint32_t) casterBox.top * width + (std::uint32_t) casterBox.left;
    auto pixels =
        CasterPixels {.base = 0u - corner, .width = width, .ink = casterBox};
    auto plan = planShadow(pixels, shift, weights, landing);

    if (!plan)
        return shadow;

    auto coverage = Vector<std::uint32_t> {};
    coverage.resize((int) plan->coverageWords, 0u);

    if (backend == Backend::executor)
        blurOnExecutor(*plan, wordsOf(weights), wordsOf(caster.pixels), coverage);
    else
        blurOnDevice(*plan, wordsOf(weights), wordsOf(caster.pixels), coverage);

    auto at = (int) plan->coverageBase;

    for (auto row = plan->lit.top; row < plan->lit.bottom; ++row)
        for (auto x = plan->lit.left; x < plan->lit.right; ++x)
            shadow.at(x - frame.left, row - frame.top) =
                (std::uint8_t) coverage[at++];

    return shadow;
}
} // namespace eacp::CanvasGPU
