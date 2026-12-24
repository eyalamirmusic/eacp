#include "ComputeCanvas.h"
#include "CoverageKernels.h"
#include "Elapsed.h"
#include "GradientKernels.h"
#include "LayerKernels.h"

#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <limits>
#include <span>
#include <stdexcept>

namespace eacp::CanvasGPU
{
using namespace Canvas;

enum class PaintKind
{
    coverage,
    gradient,
    hairline,
    clear,
    landing
};

// The canvas or a layer: pixel (x, y) of the canvas is word base + y * width + x of
// the surface, wrapping at 2^32.
struct ComputeCanvas::TargetPixels
{
    int surface = 0;
    std::uint32_t base = 0;
    std::uint32_t width = 0;
};

// One paint dispatch series: pixels [first, first + count) of a rectangle of
// the canvas (rows from the top), whose coverage within the window comes from
// the kernel's coverage or the uploaded words at `base`.
// A gradient: that rectangle, counted in the target's own box, its record at word
// `base` of the gradient records.
// A hairline: the kernel's items [first, first + count) of a thin stroke's block at
// `base`, into the window's words of `how`, all counted in the target's own box,
// boxWidth by boxHeight.
// A clear: the target's words [first, first + count).
// A landing: `layer` onto the target by `how`'s blend, through its clip.
struct ComputeCanvas::PaintCall
{
    PaintKind kind = PaintKind::coverage;
    TargetPixels target;
    TargetPixels layer;
    unsigned landingAlpha = 255;
    bool byLayerRule = false;
    int boxWidth = 0;
    int boxHeight = 0;
    std::uint32_t records = 0;
    bool uploaded = false;
    ComputeCanvas::Paint how;
    std::uint32_t base = 0;
    int rectLeft = 0;
    int rectTop = 0;
    int rectWidth = 0;
    std::int64_t first = 0;
    std::int64_t count = 0;
    int windowLeft = 0;
    int windowTop = 0;
    int windowWidth = 0;
    int windowRows = 0;
};

namespace
{
using PaintCall = ComputeCanvas::PaintCall;

// The most paints one submission holds.
constexpr int batchPaints = 1024;

// The most gradient ramp words one submission holds: room for the largest
// ramp (largestGradientCells) with the dither ranks.
constexpr std::int64_t gradientRampWords = std::int64_t {1} << 24;

template <typename T>
std::span<T> spanOf(Vector<T>& values)
{
    return {values.data(), (std::size_t) values.size()};
}

template <typename T>
std::span<const T> constSpanOf(const Vector<T>& values)
{
    return {values.data(), (std::size_t) values.size()};
}

void require(bool condition, const char* what)
{
    if (!condition)
        throw std::logic_error(what);
}

template <typename Kernel>
void setPaint(Kernel& kernel, const PaintCall& paint, int width, std::int64_t first)
{
    kernel.firstPixel = (unsigned) first;
    kernel.pixelCount = (unsigned) (paint.first + paint.count);
    kernel.canvasWidth = (unsigned) width;
    kernel.rectLeft = (unsigned) paint.rectLeft;
    kernel.rectTop = (unsigned) paint.rectTop;
    kernel.rectWidth = (unsigned) std::max(paint.rectWidth, 1);
    kernel.windowLeft = (unsigned) paint.windowLeft;
    kernel.windowTop = (unsigned) paint.windowTop;
    kernel.windowWidth = (unsigned) paint.windowWidth;
    kernel.windowRows = (unsigned) paint.windowRows;
    kernel.coverageBase = paint.base;
    kernel.mode = paint.how.mode;
    kernel.clipRule = paint.how.clipRule;
    kernel.color = paint.how.color;
    kernel.blend = paint.how.blend;
    kernel.clipBase = paint.how.clipBase;
    kernel.sourceClipBase = paint.how.sourceClipBase;
    kernel.resolveSums = paint.how.resolveSums;
    kernel.sumsBase = paint.how.sumsBase;
    kernel.sumsLeft = (unsigned) paint.how.sumsLeft;
    kernel.sumsTop = (unsigned) paint.how.sumsTop;
    kernel.sumsWidth = (unsigned) paint.how.sumsWidth;
    kernel.tableBase = paint.how.tableBase;
    kernel.targetBase = paint.target.base;
    kernel.targetWidth = paint.target.width;
}

template <typename Kernel>
void setHairline(Kernel& kernel, const PaintCall& call, std::int64_t first)
{
    auto prefixAt = call.base + (std::uint32_t) hairlineTableWords;
    kernel.firstItem = (unsigned) first;
    kernel.itemEnd = (unsigned) (call.first + call.count);
    kernel.recordCount = call.records;
    kernel.tableBase = call.base;
    kernel.prefixBase = prefixAt;
    kernel.recordBase = prefixAt + ((call.records + 3u) & ~3u);
    kernel.canvasWidth = (unsigned) call.boxWidth;
    kernel.canvasHeight = (unsigned) call.boxHeight;
    kernel.sumsBase = call.how.sumsBase;
    kernel.sumsLeft = (unsigned) call.how.sumsLeft;
    kernel.sumsTop = (unsigned) call.how.sumsTop;
    kernel.sumsWidth = (unsigned) call.how.sumsWidth;
    kernel.sumsRows = (unsigned) call.how.sumsRows;
}

// Dispatches of at most PaintKernel::paintPixels threads each.
template <typename Dispatch>
void inDispatches(const PaintCall& call, Dispatch&& dispatch)
{
    for (auto first = call.first; first < call.first + call.count;
         first += PaintKernel::paintPixels)
        dispatch(first,
                 (int) std::min<std::int64_t>(PaintKernel::paintPixels,
                                              call.first + call.count - first));
}

void setGradient(GradientPixelKernel& kernel,
                 const PaintCall& call,
                 int width,
                 std::int64_t first)
{
    kernel.firstPixel = (unsigned) first;
    kernel.pixelCount = (unsigned) (call.first + call.count);
    kernel.canvasWidth = (unsigned) width;
    kernel.rectLeft = (unsigned) call.rectLeft;
    kernel.rectTop = (unsigned) call.rectTop;
    kernel.rectWidth = (unsigned) std::max(call.rectWidth, 1);
    kernel.record = call.base;
    kernel.clipBase = call.how.clipBase;
    kernel.targetWidth = call.target.width;
}

void setClear(ClearKernel& kernel, const PaintCall& call, std::int64_t first)
{
    kernel.firstPixel = (unsigned) first;
    kernel.pixelCount = (unsigned) (call.first + call.count);
}

void setLanding(LandingKernelBase& kernel,
                const PaintCall& call,
                int width,
                std::int64_t first)
{
    kernel.firstPixel = (unsigned) first;
    kernel.pixelCount = (unsigned) (call.first + call.count);
    kernel.rectLeft = (unsigned) call.rectLeft;
    kernel.rectTop = (unsigned) call.rectTop;
    kernel.rectWidth = (unsigned) std::max(call.rectWidth, 1);
    kernel.layerBase = call.layer.base;
    kernel.layerWidth = call.layer.width;
    kernel.clipped = call.how.clipRule == PaintKernel::noClip ? 0u : 1u;
    kernel.clipBase = call.how.clipBase;
    kernel.clipWidth = (unsigned) width;
    kernel.targetBase = call.target.base;
    kernel.targetWidth = call.target.width;
    kernel.alpha = call.landingAlpha;
    kernel.blend = call.how.blend;
    kernel.byLayerRule = call.byLayerRule ? 1u : 0u;
}

bool hasAdvancedBlend(const PaintCall& call)
{
    return !isBasicBlend((BlendMode) call.how.blend);
}

bool isAdvancedGradient(const PaintCall& call)
{
    return call.kind == PaintKind::gradient && hasAdvancedBlend(call);
}

bool isAdvancedPaint(const PaintCall& call)
{
    return call.kind == PaintKind::coverage
           && call.how.mode == PaintKernel::colorMode && hasAdvancedBlend(call);
}

bool isBasicLanding(const PaintCall& call)
{
    return call.kind == PaintKind::landing && !hasAdvancedBlend(call);
}

bool isAdvancedLanding(const PaintCall& call)
{
    return call.kind == PaintKind::landing && hasAdvancedBlend(call);
}

bool isClear(const PaintCall& call)
{
    return call.kind == PaintKind::clear;
}
} // namespace

struct ComputeCanvas::Engine
{
    virtual ~Engine() = default;

    // The rows of the next submissions, their state zeroed, the coverage words
    // they write (kept from earlier submissions when it does not grow), the
    // coverage words uploaded from the CPU and thin strokes' blocks (kept when
    // there are none).
    virtual void upload(const Vector<std::int32_t>& pieces,
                        const Vector<std::uint32_t>& rows,
                        std::int64_t scratchWords,
                        int slots,
                        std::int64_t coverageWords,
                        const Vector<std::uint32_t>& uploaded,
                        const Vector<std::uint32_t>& hairline) = 0;

    // One submission: the coverage kernel over `items`, then every paint in
    // order; waits for it and returns its seconds, commit to completion.
    virtual double submit(const Vector<std::uint32_t>& items,
                          const Vector<PaintCall>& paints) = 0;

    virtual Vector<std::int32_t> readState(int slots) = 0;

    // Gradient records and ramps (the dither ranks first) for the next
    // submissions; kept when there are no records.
    virtual void uploadGradients(const Vector<std::uint32_t>& records,
                                 const Vector<std::uint32_t>& ramps) = 0;

    // Thin strokes' window words, replaced by `words` zeros.
    virtual void growSums(std::int64_t words) = 0;

    // The clip buffer's slots of one word a pixel: grown to `slots`, keeping
    // the slots it had, or one slot read or written.
    virtual void growClip(int slots) = 0;
    virtual Vector<std::uint32_t> readClip(int slot) = 0;
    virtual void writeClip(int slot, const Vector<std::uint32_t>& words) = 0;

    // The next surface, for a layer's pixels; the canvas is surface 0.
    virtual void addSurface(std::int64_t words) = 0;
    virtual Vector<std::uint32_t> readTarget() = 0;

    // GPU seconds the API reported for the submissions so far.
    double gpuSeconds = 0;
};

namespace
{
class ExecutorEngine final : public ComputeCanvas::Engine
{
public:
    ExecutorEngine(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
    {
        clip.resize(std::max(width * height, 1), 0u);
        surfaces.create().resize(width * height, 0u);
        gradientRecords.resize(gradientRecordWords, 0u);
        gradientRamps = gradientDitherWordsOf();
        sums.resize(hairlineSumWords, 0u);
        hairline.resize(hairlineTableWords, 0u);
    }

    void upload(const Vector<std::int32_t>& piecesToUse,
                const Vector<std::uint32_t>& rowsToUse,
                std::int64_t scratchWords,
                int slots,
                std::int64_t coverageWords,
                const Vector<std::uint32_t>& uploadedToUse,
                const Vector<std::uint32_t>& hairlineToUse) override
    {
        pieces = piecesToUse;
        rows = rowsToUse;
        uploaded = uploadedToUse;

        if (!hairlineToUse.empty())
            hairline = hairlineToUse;

        while (pieces.size() < 4)
            pieces.add(0);

        if (rows.empty())
            rows.add(0u);

        if (uploaded.empty())
            uploaded.add(0u);

        scratch.resize((int) std::max(scratchWords, std::int64_t {1}), 0);
        state.clear();
        state.resize(std::max(slots, 1) * coverageStateWords, 0);

        if (coverage.size() < std::max(coverageWords, std::int64_t {1}))
            coverage.resize((int) std::max(coverageWords, std::int64_t {1}), 0u);
    }

    double submit(const Vector<std::uint32_t>& items,
                  const Vector<PaintCall>& paints) override
    {
        auto started = std::chrono::steady_clock::now();

        if (!items.empty())
        {
            auto bindings = GPU::CpuCompute::Bindings {};
            bindings.set(coverageKernel.pieces, constSpanOf(pieces));
            bindings.set(coverageKernel.rows, constSpanOf(rows));
            bindings.set(coverageKernel.items, constSpanOf(items));
            bindings.set(coverageKernel.state, spanOf(state));
            bindings.set(coverageKernel.scratch, spanOf(scratch));
            bindings.set(coverageKernel.coverage, spanOf(coverage));
            coverageExecutor.dispatch(bindings, items.size() / 2);
        }

        for (const auto& paint: paints)
            run(paint);

        return secondsSince(started);
    }

    Vector<std::int32_t> readState(int) override { return state; }

    void uploadGradients(const Vector<std::uint32_t>& records,
                         const Vector<std::uint32_t>& ramps) override
    {
        if (records.empty())
            return;

        gradientRecords = records;
        gradientRamps = ramps;
    }

    void growSums(std::int64_t words) override
    {
        sums.clear();
        sums.resize((int) std::max<std::int64_t>(words, hairlineSumWords), 0u);
    }

    void growClip(int slots) override
    {
        clip.resize(slots * std::max(width * height, 1), 0u);
    }

    Vector<std::uint32_t> readClip(int slot) override
    {
        auto pixels = width * height;
        auto words = Vector<std::uint32_t> {};

        for (auto i = 0; i < pixels; ++i)
            words.add(clip[slot * pixels + i]);

        return words;
    }

    void writeClip(int slot, const Vector<std::uint32_t>& words) override
    {
        for (auto i = 0; i < words.size(); ++i)
            clip[slot * width * height + i] = words[i];
    }

    void addSurface(std::int64_t words) override
    {
        surfaces.create().resize((int) words, 0u);
    }

    Vector<std::uint32_t> readTarget() override { return surfaces[0]; }

private:
    template <typename Kernel>
    struct Painter
    {
        Kernel kernel;
        GPU::CpuCompute::Executor executor {kernel};
    };

    template <typename Kernel>
    static Painter<Kernel>& made(std::unique_ptr<Painter<Kernel>>& painter)
    {
        if (!painter)
            painter = std::make_unique<Painter<Kernel>>();

        return *painter;
    }

    void run(const PaintCall& paint)
    {
        switch (paint.kind)
        {
            case PaintKind::gradient:
                if (isAdvancedGradient(paint))
                    runGradient(made(advancedGradient), paint);
                else
                    runGradient(basicGradient, paint);
                break;
            case PaintKind::hairline:
                runHairline(paint);
                break;
            case PaintKind::clear:
                runClear(made(clearing), paint);
                break;
            case PaintKind::landing:
                if (isAdvancedLanding(paint))
                    runLanding(made(advancedLanding), paint);
                else
                    runLanding(made(basicLanding), paint);
                break;
            case PaintKind::coverage:
                if (isAdvancedPaint(paint))
                    runPaint(made(advancedPaint), paint);
                else
                    runPaint(basicPaint, paint);
                break;
        }
    }

    void runHairline(const PaintCall& paint)
    {
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(hairlineKernel.hairline, constSpanOf(hairline));
        bindings.set(hairlineKernel.sums, spanOf(sums));

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setHairline(hairlineKernel, paint, first);
            hairlineExecutor.dispatch(bindings, threads);
        };
        inDispatches(paint, dispatch);
    }

    void runClear(Painter<ClearKernel>& painter, const PaintCall& paint)
    {
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(painter.kernel.target, spanOf(surfaces[paint.target.surface]));

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setClear(painter.kernel, paint, first);
            painter.executor.dispatch(bindings, threads);
        };
        inDispatches(paint, dispatch);
    }

    template <typename Kernel>
    void runLanding(Painter<Kernel>& painter, const PaintCall& paint)
    {
        auto& kernel = painter.kernel;
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(kernel.layer, constSpanOf(surfaces[paint.layer.surface]));
        bindings.set(kernel.clip, constSpanOf(clip));
        bindings.set(kernel.target, spanOf(surfaces[paint.target.surface]));

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setLanding(kernel, paint, width, first);
            painter.executor.dispatch(bindings, threads);
        };
        inDispatches(paint, dispatch);
    }

    template <typename Kernel>
    void runPaint(Painter<Kernel>& painter, const PaintCall& paint)
    {
        auto& kernel = painter.kernel;
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(kernel.coverage,
                     paint.uploaded ? constSpanOf(uploaded) : constSpanOf(coverage));
        bindings.set(kernel.clip, spanOf(clip));
        bindings.set(kernel.target, spanOf(surfaces[paint.target.surface]));
        bindings.set(kernel.sums, spanOf(sums));
        bindings.set(kernel.hairline, constSpanOf(hairline));

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setPaint(kernel, paint, width, first);
            painter.executor.dispatch(bindings, threads);
        };
        inDispatches(paint, dispatch);
    }

    template <typename Kernel>
    void runGradient(Painter<Kernel>& painter, const PaintCall& paint)
    {
        auto& kernel = painter.kernel;
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(kernel.records, constSpanOf(gradientRecords));
        bindings.set(kernel.ramps, constSpanOf(gradientRamps));
        bindings.set(kernel.clip, constSpanOf(clip));
        bindings.set(kernel.target, spanOf(surfaces[paint.target.surface]));

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setGradient(kernel, paint, width, first);
            painter.executor.dispatch(bindings, threads);
        };
        inDispatches(paint, dispatch);
    }

    int width;
    int height;
    CoverageKernel coverageKernel;
    Painter<PaintKernel> basicPaint;
    std::unique_ptr<Painter<AdvancedPaintKernel>> advancedPaint;
    Painter<GradientKernel> basicGradient;
    std::unique_ptr<Painter<AdvancedGradientKernel>> advancedGradient;
    std::unique_ptr<Painter<ClearKernel>> clearing;
    std::unique_ptr<Painter<LandingKernel>> basicLanding;
    std::unique_ptr<Painter<AdvancedLandingKernel>> advancedLanding;
    HairlineKernel hairlineKernel;
    GPU::CpuCompute::Executor coverageExecutor {coverageKernel};
    GPU::CpuCompute::Executor hairlineExecutor {hairlineKernel};
    Vector<std::uint32_t> gradientRecords;
    Vector<std::uint32_t> gradientRamps;
    Vector<std::uint32_t> hairline;
    Vector<std::uint32_t> sums;
    Vector<std::int32_t> pieces;
    Vector<std::uint32_t> rows;
    Vector<std::int32_t> scratch;
    Vector<std::int32_t> state;
    Vector<std::uint32_t> coverage;
    Vector<std::uint32_t> uploaded;
    Vector<std::uint32_t> clip;
    Vector<Vector<std::uint32_t>> surfaces;
};

// A buffer that grows as needed and is otherwise reused.
struct GrowingBuffer
{
    explicit GrowingBuffer(GPU::Device& device)
        : buffer(device.makeBuffer(smallest))
    {
    }

    // A whole uint4, which a kernel may read at index 0.
    static constexpr std::int64_t smallest = 16;

    void reserve(GPU::Device& device, std::int64_t bytes)
    {
        if (bytes > capacity)
        {
            buffer = device.makeBuffer(bytes);
            capacity = bytes;
        }
    }

    template <typename T>
    void write(GPU::Device& device, const Vector<T>& values)
    {
        if (values.empty())
            return;

        reserve(device, 4 * values.size());
        buffer.update(values.data(), 4 * values.size());
    }

    GPU::Buffer buffer;
    std::int64_t capacity = smallest;
};

class DeviceEngine final : public ComputeCanvas::Engine
{
public:
    DeviceEngine(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
        , device(GPU::Device::shared())
        , pixelBytes(4 * std::max(width * height, 1))
        , clip(device.makeBuffer(pixelBytes))
        , pieces(device)
        , rows(device)
        , items(device)
        , scratch(device)
        , state(device)
        , coverage(device)
        , uploaded(device)
        , gradientRecords(device)
        , gradientRamps(device)
        , hairline(device)
        , sums(device.makeBuffer(4 * hairlineSumWords))
    {
        auto zeros = Vector<std::uint32_t> {};
        zeros.resize(std::max(width * height, 1), 0u);
        clip.update(zeros.data(), pixelBytes);
        surfaces.add(device.makeBuffer(pixelBytes));
        surfaces[0].update(zeros.data(), pixelBytes);
        auto record = Vector<std::uint32_t> {};
        record.resize(gradientRecordWords, 0u);
        uploadGradients(record, gradientDitherWordsOf());
        auto table = Vector<std::uint32_t> {};
        table.resize(hairlineTableWords, 0u);
        hairline.write(device, table);
        sums.update(table.data(), 4 * hairlineSumWords);
        coverageKernel.prepare(device);
        paintKernel.prepare(device);
        gradientKernel.prepare(device);
        hairlineKernel.prepare(device);
    }

    void upload(const Vector<std::int32_t>& piecesToUse,
                const Vector<std::uint32_t>& rowsToUse,
                std::int64_t scratchWords,
                int slots,
                std::int64_t coverageWords,
                const Vector<std::uint32_t>& uploadedToUse,
                const Vector<std::uint32_t>& hairlineToUse) override
    {
        pieces.write(device, piecesToUse);
        rows.write(device, rowsToUse);
        uploaded.write(device, uploadedToUse);
        hairline.write(device, hairlineToUse);
        scratch.reserve(device, 4 * std::max(scratchWords, std::int64_t {1}));
        coverage.reserve(device, 4 * std::max(coverageWords, std::int64_t {1}));

        if (slots > 0)
        {
            zeros.resize(std::max(zeros.size(), slots * coverageStateWords), 0);
            state.reserve(device, 4 * slots * coverageStateWords);
            state.buffer.update(zeros.data(), 4 * slots * coverageStateWords);
        }
    }

    double submit(const Vector<std::uint32_t>& itemsToUse,
                  const Vector<PaintCall>& paints) override
    {
        items.write(device, itemsToUse);

        auto prepareFor = [&](auto& kernel, bool (*isDrawnBy)(const PaintCall&))
        {
            if (!kernel && std::any_of(paints.begin(), paints.end(), isDrawnBy))
                kernel.emplace().prepare(device);
        };
        prepareFor(advancedPaintKernel, isAdvancedPaint);
        prepareFor(advancedGradientKernel, isAdvancedGradient);
        prepareFor(clearKernel, isClear);
        prepareFor(landingKernel, isBasicLanding);
        prepareFor(advancedLandingKernel, isAdvancedLanding);

        auto started = std::chrono::steady_clock::now();
        auto commands = device.makeCommandBuffer();

        {
            auto pass = commands.beginCompute("canvas");

            if (!itemsToUse.empty())
            {
                coverageKernel.pieces = pieces.buffer;
                coverageKernel.rows = rows.buffer;
                coverageKernel.items = items.buffer;
                coverageKernel.state = state.buffer;
                coverageKernel.scratch = scratch.buffer;
                coverageKernel.coverage = coverage.buffer;
                pass.dispatch(coverageKernel, itemsToUse.size() / 2);
            }

            for (const auto& paint: paints)
                dispatch(pass, paint);
        }

        commands.commit();
        gpuSeconds += commands.timings().milliseconds / 1000;
        return secondsSince(started);
    }

    Vector<std::int32_t> readState(int slots) override
    {
        auto words = Vector<std::int32_t> {};
        words.resize(std::max(slots, 1) * coverageStateWords, 0);
        state.buffer.read(words.data(), 4 * words.size());
        return words;
    }

    void uploadGradients(const Vector<std::uint32_t>& records,
                         const Vector<std::uint32_t>& ramps) override
    {
        if (records.empty())
            return;

        gradientRecords.write(device, records);
        gradientRamps.write(device, ramps);
    }

    void growSums(std::int64_t words) override
    {
        auto zeros = Vector<std::uint32_t> {};
        zeros.resize((int) std::max<std::int64_t>(words, hairlineSumWords), 0u);
        sums = device.makeBuffer(4 * zeros.size());
        sums.update(zeros.data(), 4 * zeros.size());
    }

    void growClip(int slots) override
    {
        auto kept = Vector<std::uint32_t> {};
        kept.resize(clipSlots * pixelBytes / 4, 0u);
        clip.read(kept.data(), 4 * kept.size());
        kept.resize(slots * pixelBytes / 4, 0u);
        clip = device.makeBuffer(slots * pixelBytes);
        clip.update(kept.data(), 4 * kept.size());
        clipSlots = slots;
    }

    Vector<std::uint32_t> readClip(int slot) override
    {
        auto words = Vector<std::uint32_t> {};
        words.resize(pixelBytes / 4, 0u);
        clip.read(words.data(), pixelBytes, slot * pixelBytes);
        words.resize(width * height);
        return words;
    }

    void writeClip(int slot, const Vector<std::uint32_t>& words) override
    {
        if (!words.empty())
            clip.update(words.data(), 4 * words.size(), slot * pixelBytes);
    }

    void addSurface(std::int64_t words) override
    {
        surfaces.add(device.makeBuffer(4 * words));
    }

    Vector<std::uint32_t> readTarget() override { return read(surfaces[0]); }

private:
    void dispatch(GPU::ComputePass& pass, const PaintCall& paint)
    {
        switch (paint.kind)
        {
            case PaintKind::gradient:
                if (isAdvancedGradient(paint))
                    dispatchGradient(pass, *advancedGradientKernel, paint);
                else
                    dispatchGradient(pass, gradientKernel, paint);
                break;
            case PaintKind::hairline:
                dispatchHairline(pass, paint);
                break;
            case PaintKind::clear:
                dispatchClear(pass, paint);
                break;
            case PaintKind::landing:
                if (isAdvancedLanding(paint))
                    dispatchLanding(pass, *advancedLandingKernel, paint);
                else
                    dispatchLanding(pass, *landingKernel, paint);
                break;
            case PaintKind::coverage:
                if (isAdvancedPaint(paint))
                    dispatchPaint(pass, *advancedPaintKernel, paint);
                else
                    dispatchPaint(pass, paintKernel, paint);
                break;
        }
    }

    void dispatchHairline(GPU::ComputePass& pass, const PaintCall& paint)
    {
        hairlineKernel.hairline = hairline.buffer;
        hairlineKernel.sums = sums;

        auto dispatchPart = [&](std::int64_t first, int threads)
        {
            setHairline(hairlineKernel, paint, first);
            pass.dispatch(hairlineKernel, threads);
        };
        inDispatches(paint, dispatchPart);
    }

    void dispatchClear(GPU::ComputePass& pass, const PaintCall& paint)
    {
        clearKernel->target = surfaces[paint.target.surface];

        auto dispatchPart = [&](std::int64_t first, int threads)
        {
            setClear(*clearKernel, paint, first);
            pass.dispatch(*clearKernel, threads);
        };
        inDispatches(paint, dispatchPart);
    }

    template <typename Kernel>
    void dispatchLanding(GPU::ComputePass& pass,
                         Kernel& kernel,
                         const PaintCall& paint)
    {
        kernel.layer = surfaces[paint.layer.surface];
        kernel.clip = clip;
        kernel.target = surfaces[paint.target.surface];

        auto dispatchPart = [&](std::int64_t first, int threads)
        {
            setLanding(kernel, paint, width, first);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatchPart);
    }

    template <typename Kernel>
    void
        dispatchPaint(GPU::ComputePass& pass, Kernel& kernel, const PaintCall& paint)
    {
        kernel.coverage = paint.uploaded ? uploaded.buffer : coverage.buffer;
        kernel.clip = clip;
        kernel.target = surfaces[paint.target.surface];
        kernel.sums = sums;
        kernel.hairline = hairline.buffer;

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setPaint(kernel, paint, width, first);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatch);
    }

    template <typename Kernel>
    void dispatchGradient(GPU::ComputePass& pass,
                          Kernel& kernel,
                          const PaintCall& paint)
    {
        kernel.records = gradientRecords.buffer;
        kernel.ramps = gradientRamps.buffer;
        kernel.clip = clip;
        kernel.target = surfaces[paint.target.surface];

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setGradient(kernel, paint, width, first);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatch);
    }

    Vector<std::uint32_t> read(const GPU::Buffer& buffer) const
    {
        auto words = Vector<std::uint32_t> {};
        words.resize(width * height, 0u);

        if (!words.empty())
            buffer.read(words.data(), 4 * words.size());

        return words;
    }

    int clipSlots = 1;

    int width;
    int height;
    GPU::Device& device;
    std::int64_t pixelBytes;
    GPU::Buffer clip;
    Vector<GPU::Buffer> surfaces;
    GrowingBuffer pieces;
    GrowingBuffer rows;
    GrowingBuffer items;
    GrowingBuffer scratch;
    GrowingBuffer state;
    GrowingBuffer coverage;
    GrowingBuffer uploaded;
    GrowingBuffer gradientRecords;
    GrowingBuffer gradientRamps;
    GrowingBuffer hairline;
    GPU::Buffer sums;
    Vector<std::int32_t> zeros;
    CoverageKernel coverageKernel;
    PaintKernel paintKernel;
    std::optional<AdvancedPaintKernel> advancedPaintKernel;
    GradientKernel gradientKernel;
    std::optional<AdvancedGradientKernel> advancedGradientKernel;
    std::optional<ClearKernel> clearKernel;
    std::optional<LandingKernel> landingKernel;
    std::optional<AdvancedLandingKernel> advancedLandingKernel;
    HairlineKernel hairlineKernel;
};

std::unique_ptr<ComputeCanvas::Engine>
    makeEngine(int width, int height, Backend backend)
{
    require(width >= 0 && height >= 0 && width <= ComputeCanvas::largestWidth
                && height <= ComputeCanvas::largestWidth
                && (std::int64_t) width * height <= ComputeCanvas::largestPixels,
            "eacp-canvas-gpu: canvas larger than ComputeCanvas::largestWidth "
            "or largestPixels");

    if (backend == Backend::device)
        return std::make_unique<DeviceEngine>(width, height);

    return std::make_unique<ExecutorEngine>(width, height);
}

// Whether any slab of the row winds inside right of every piece, as a row cut
// by the top or bottom of the bitmap can.
bool isInsideRightOfAll(const RowPieces& rowPieces, bool evenOdd)
{
    auto changes = Vector<std::pair<std::int64_t, int>> {};

    for (const auto& piece: rowPieces)
    {
        if (piece.y0 == piece.y1)
            continue;

        auto direction = piece.y1 > piece.y0 ? 1 : -1;
        changes.add({std::min(piece.y0, piece.y1), direction});
        changes.add({std::max(piece.y0, piece.y1), -direction});
    }

    std::sort(changes.begin(), changes.end());
    auto winding = 0;

    for (auto k = 0; k < changes.size(); ++k)
    {
        winding += changes[k].second;

        auto slabEnds =
            k + 1 == changes.size() || changes[k + 1].first != changes[k].first;

        if (slabEnds && (evenOdd ? (winding & 1) != 0 : winding != 0))
            return true;
    }

    return false;
}

bool hasCurves(const Path& path)
{
    for (const auto& element: path.getElements())
        if (element.verb == Verb::quad || element.verb == Verb::cubic)
            return true;

    return false;
}

std::optional<SubpixelBox> boxRouteOf(const Path& path,
                                      const Vector<Polygon>& polygons)
{
    if (hasCurves(path))
        return std::nullopt;

    return findAxisAlignedBox(polygons);
}
} // namespace

// One fill or clip as it waits: the band of rows (from the bottom) and the
// window of columns of `box` where its coverage can be other than zero, and either
// the edge pieces for the kernel or coverage the CPU worked out.
struct ComputeCanvas::Fill
{
    Paint how;
    PixelBox box;
    bool evenOdd = false;
    int firstRow = 0;
    int lastRow = -1;
    int firstColumn = 0;
    int columns = 0;
    const EdgePieces* edges = nullptr;
    Vector<std::uint32_t> uploaded;

    // Per row of the band.
    Vector<std::int64_t> crossings;
    Vector<std::int64_t> scratchWords;
    Vector<double> bounds;

    bool isEmpty() const { return columns <= 0 || lastRow < firstRow; }
    int rows() const { return isEmpty() ? 0 : lastRow - firstRow + 1; }
    std::int64_t windowPixels() const { return (std::int64_t) rows() * columns; }
};

// Fills gathered for one submission: the rows of every fill for one coverage
// dispatch, each fill's coverage in its own words, and the paints in order.
struct ComputeCanvas::Batch
{
    Vector<std::int32_t> pieces;
    Vector<std::uint32_t> rows;
    Vector<double> bounds;
    std::int64_t scratchWords = 0;
    std::int64_t coverageWords = 0;
    std::int64_t coverFuel = 0;
    std::int64_t paintPixels = 0;
    Vector<std::uint32_t> uploaded;
    Vector<PaintCall> paints;
    Vector<std::uint32_t> gradientRecords;
    Vector<std::uint32_t> gradientRamps;
    Vector<std::uint32_t> hairline;

    int slots() const { return rows.size() / coverageRowWords; }

    void clear()
    {
        pieces.clear();
        rows.clear();
        bounds.clear();
        scratchWords = 0;
        coverageWords = 0;
        coverFuel = 0;
        paintPixels = 0;
        uploaded.clear();
        paints.clear();
        gradientRecords.clear();
        gradientRamps.clear();
        hairline.clear();
    }

    // Rows [from, to) of the fill's band, writing coverage from `base` on.
    void addRows(const Fill& fill, int from, int to, std::uint32_t base)
    {
        for (auto k = from; k < to; ++k)
        {
            auto row = fill.firstRow + k;
            auto rowPieces = fill.edges->row(row);

            while (pieces.size() % 4 != 0)
                pieces.add(0);

            auto first = (std::uint32_t) (pieces.size() / 4);

            for (const auto& piece: rowPieces)
                for (auto value: {piece.x0, piece.y0, piece.x1, piece.y1})
                    pieces.add((std::int32_t) value);

            auto orderAt = (std::uint32_t) pieces.size();
            auto order = Vector<std::int32_t> {};

            for (auto i = 0; i < rowPieces.size(); ++i)
                order.add(i);

            std::stable_sort(order.begin(),
                             order.end(),
                             [&](std::int32_t a, std::int32_t b)
                             {
                                 const auto& p = rowPieces[a];
                                 const auto& q = rowPieces[b];
                                 return std::min(p.y0, p.y1) < std::min(q.y0, q.y1);
                             });

            for (auto i: order)
                pieces.add(i);

            for (auto value:
                 {first,
                  (std::uint32_t) rowPieces.size(),
                  (std::uint32_t) scratchWords,
                  (std::uint32_t) row,
                  (std::uint32_t) fill.crossings[k],
                  orderAt,
                  (std::uint32_t) fill.firstColumn,
                  (std::uint32_t) fill.columns,
                  base + (std::uint32_t) ((fill.lastRow - row) * fill.columns),
                  fill.evenOdd ? 1u : 0u,
                  0u,
                  0u})
                rows.add(value);

            scratchWords += fill.scratchWords[k];
        }
    }
};

ComputeCanvas::ComputeCanvas(int widthToUse,
                             int heightToUse,
                             Backend backend,
                             CoverageLimits limitsToUse)
    : width(widthToUse)
    , height(heightToUse)
    , limits(limitsToUse)
    , engine(makeEngine(widthToUse, heightToUse, backend))
    , batch(std::make_unique<Batch>())
{
    require(limits.threadFuel >= 1 && limits.threadFuel < (std::int64_t {1} << 30),
            "eacp-canvas-gpu: threadFuel out of range");
    require(limits.submissionFuel >= limits.threadFuel + CoverageCost::maxStep,
            "eacp-canvas-gpu: submissionFuel below one thread's bound");

    auto pixels = std::max<std::int64_t>((std::int64_t) width * height, 1);
    maxSlots = (int) std::clamp<std::int64_t>(
        limits.clipSlotWords / pixels, 1, largestSlotCount);
    slotUses.add(0);
    slotSupport.add(PixelBox {});
    surfaces.add({.words = pixels, .isFree = false});
}

ComputeCanvas::~ComputeCanvas() = default;

bool ComputeCanvas::hasDevice()
{
    return GPU::Device::shared().isValid();
}

std::string ComputeCanvas::deviceName()
{
    return hasDevice() ? GPU::Device::shared().name() : std::string {};
}

bool ComputeCanvas::Paint::paints() const
{
    return mode == PaintKernel::paintMode || mode == PaintKernel::colorMode
           || mode == PaintKernel::ribbonMode;
}

const CoverageStatistics& ComputeCanvas::statistics() const
{
    flush();
    return stats;
}

namespace
{
// The coverage of a fill, its window on the canvas; what it paints is still to be
// set.
PaintCall coverageCallOf(const ComputeCanvas::Fill& fill)
{
    auto paint = PaintCall {};
    paint.uploaded = !fill.uploaded.empty();
    paint.how = fill.how;

    if (!fill.isEmpty())
    {
        paint.windowLeft = fill.box.left + fill.firstColumn;
        paint.windowTop = fill.box.bottom - 1 - fill.lastRow;
        paint.windowWidth = fill.columns;
        paint.windowRows = fill.rows();
    }

    return paint;
}

void paintBox(PaintCall& paint, const PixelBox& box)
{
    paint.rectLeft = box.left;
    paint.rectTop = box.top;
    paint.rectWidth = box.right - box.left;
    paint.count = (std::int64_t) paint.rectWidth * (box.bottom - box.top);
}

void recordSubmission(CoverageStatistics& stats,
                      const CoverageLimits& limits,
                      double seconds,
                      std::int64_t bound,
                      std::int64_t used)
{
    require(bound <= limits.submissionFuel,
            "eacp-canvas-gpu: submission bound exceeded");
    ++stats.submissions;
    stats.coverageSeconds += seconds;
    stats.largestSubmissionBound = std::max(stats.largestSubmissionBound, bound);
    stats.largestSubmissionUsed = std::max(stats.largestSubmissionUsed, used);

    if (seconds > stats.longestSubmission)
    {
        stats.longestSubmission = seconds;
        stats.longestSubmissionUsed = used;
    }
}

double submitCounted(ComputeCanvas::Engine& engine,
                     CoverageStatistics& stats,
                     const Vector<std::uint32_t>& items,
                     const Vector<PaintCall>& paints)
{
    auto gpuBefore = engine.gpuSeconds;
    auto seconds = engine.submit(items, paints);
    stats.gpuSeconds += engine.gpuSeconds - gpuBefore;
    return seconds;
}

// Paints of at most submissionFuel pixels in all, in one submission.
void paintAll(ComputeCanvas::Engine& engine,
              CoverageStatistics& stats,
              const CoverageLimits& limits,
              const Vector<PaintCall>& paints,
              std::int64_t pixels)
{
    auto seconds = submitCounted(engine, stats, {}, paints);
    recordSubmission(stats, limits, seconds, pixels, pixels);
}

// Runs the uploaded rows to the end. Each submission grants every unfinished
// row an equal share of the submission's fuel, at most threadFuel and never
// more than the row's remaining work bound, and holds only as many rows as the
// submission's bound allows. After each submission the kernel's own count of
// what each row spent comes back and is checked against its grant and the
// work bound. The paints join the first submission when its grants cover
// every row's whole bound and the submission's bound allows them; returns
// whether they did.
bool coverRows(ComputeCanvas::Engine& engine,
               CoverageStatistics& stats,
               const CoverageLimits& limits,
               Vector<double> remaining,
               const Vector<PaintCall>& paints,
               std::int64_t paintPixels)
{
    using CoverageCost::maxStep;

    auto slots = remaining.size();
    auto done = Vector<char> {};
    done.resize(slots, false);
    auto unfinished = slots;
    auto first = true;
    auto painted = false;

    while (unfinished > 0)
    {
        auto share = std::clamp(limits.submissionFuel / unfinished - maxStep,
                                std::int64_t {1},
                                limits.threadFuel);
        auto items = Vector<std::uint32_t> {};
        auto grants = Vector<std::int64_t> {};
        auto bound = std::int64_t {0};
        auto coversAll = true;

        for (auto slot = 0; slot < slots; ++slot)
        {
            if (done[slot])
                continue;

            auto whole = (std::int64_t) std::max(1.0, std::ceil(remaining[slot]));
            auto grant = std::min(share, whole);

            if (bound + grant + maxStep > limits.submissionFuel)
            {
                coversAll = false;
                break;
            }

            coversAll = coversAll && grant >= whole;
            items.add((std::uint32_t) slot);
            items.add((std::uint32_t) grant);
            grants.add(grant);
            bound += grant + maxStep;
        }

        require(!grants.empty(), "eacp-canvas-gpu: a submission holds no row");

        auto withPaints = first && !paints.empty() && coversAll
                          && bound + paintPixels <= limits.submissionFuel;
        auto seconds = submitCounted(
            engine, stats, items, withPaints ? paints : Vector<PaintCall> {});
        auto readStarted = std::chrono::steady_clock::now();
        auto state = engine.readState(slots);
        stats.readbackSeconds += secondsSince(readStarted);
        auto submissionUsed = withPaints ? paintPixels : std::int64_t {0};

        for (auto k = 0; k < grants.size(); ++k)
        {
            auto slot = (int) items[2 * k];
            auto at = slot * coverageStateWords;
            auto used = (std::int64_t) state[at + coverageUsedWord];
            auto finished = state[at + coveragePhaseWord] == coverageDone;

            require(state[at + coveragePhaseWord] != coverageOverflow,
                    "eacp-canvas-gpu: a row found more crossings than its bound");
            require(used >= 0 && used < grants[k] + maxStep,
                    "eacp-canvas-gpu: a thread overran its fuel");
            require(finished || (double) grants[k] < remaining[slot],
                    "eacp-canvas-gpu: a row exceeded its work bound");

            remaining[slot] -= (double) used;
            submissionUsed += used;
            stats.largestGrant = std::max(stats.largestGrant, grants[k]);
            stats.largestThreadUsed = std::max(stats.largestThreadUsed, used);

            if (finished)
            {
                done[slot] = true;
                --unfinished;
            }
        }

        recordSubmission(stats,
                         limits,
                         seconds,
                         bound + (withPaints ? paintPixels : 0),
                         submissionUsed);
        painted = painted || withPaints;
        first = false;
    }

    return painted;
}
} // namespace

void ComputeCanvas::coverEdges(const EdgePieces& edges,
                               FillRule rule,
                               const Paint& how,
                               const PixelBox& box,
                               int fromRow,
                               int toRow)
{
    auto planned = std::chrono::steady_clock::now();
    auto boxWidth = box.right - box.left;
    auto fill = Fill {};
    fill.how = how;
    fill.box = box;
    fill.evenOdd = rule == FillRule::evenOdd;
    fill.edges = &edges;

    auto left = std::numeric_limits<std::int64_t>::max();
    auto right = std::numeric_limits<std::int64_t>::min();

    for (auto row = std::max(fromRow, 0); row < std::min(edges.height, toRow); ++row)
    {
        auto rowPieces = edges.row(row);

        if (rowPieces.empty())
            continue;

        if (fill.lastRow < fill.firstRow)
            fill.firstRow = row;

        fill.lastRow = row;

        for (const auto& piece: rowPieces)
        {
            left = std::min({left, piece.x0, piece.x1});
            right = std::max({right, piece.x0, piece.x1});
        }
    }

    // Pieces lie within [0, boxWidth] pixels; coverage is zero left of the first
    // and right of the last too, unless a slab of a row is inside there.
    if (fill.lastRow >= fill.firstRow && left / 4096 < boxWidth)
    {
        auto lastColumn = std::min<std::int64_t>(right / 4096, boxWidth - 1);

        for (auto row = fill.firstRow; row <= fill.lastRow; ++row)
            if (isInsideRightOfAll(edges.row(row), fill.evenOdd))
                lastColumn = boxWidth - 1;

        fill.firstColumn = (int) (left / 4096);
        fill.columns = (int) lastColumn - fill.firstColumn + 1;
    }

    for (auto k = 0; k < fill.rows(); ++k)
    {
        auto rowPieces = edges.row(fill.firstRow + k);
        auto crossings = coverageCrossingBound(rowPieces);
        auto words = coverageScratchWords(rowPieces.size(), crossings, fill.columns);

        if (words > limits.scratchWords)
            throw std::length_error("eacp-canvas-gpu: a row's coverage scratch "
                                    "exceeds CoverageLimits::scratchWords");

        fill.crossings.add(crossings);
        fill.scratchWords.add(words);
        fill.bounds.add(coverageWorkBound(rowPieces, crossings, fill.columns));
    }

    stats.planSeconds += secondsSince(planned);
    enqueue(fill);
}

// Coverage worked out on the CPU, uploaded within its nonzero bounds.
void ComputeCanvas::coverMask(const MaskWindow& window,
                              const Paint& how,
                              const PixelBox& box,
                              int fromRow,
                              int toRow)
{
    auto boxHeight = box.bottom - box.top;
    auto fill = Fill {};
    fill.how = how;
    fill.box = box;

    const auto& coverage = window.mask;
    auto top = coverage.height;
    auto bottom = -1;
    auto leftmost = coverage.width;
    auto rightmost = -1;
    auto firstY = (int) std::max<std::int64_t>(
        0, (std::int64_t) boxHeight - toRow - window.top);
    auto endY = (int) std::min<std::int64_t>(
        coverage.height, (std::int64_t) boxHeight - fromRow - window.top);

    for (auto y = firstY; y < endY; ++y)
    {
        const auto* row = coverage.pixels.data() + (std::int64_t) y * coverage.width;
        auto end = row + coverage.width;
        auto first = std::find_if(row, end, [](auto v) { return v != 0; });

        if (first == end)
            continue;

        auto last = end - 1;

        while (*last == 0)
            --last;

        top = std::min(top, y);
        bottom = y;
        leftmost = std::min(leftmost, (int) (first - row));
        rightmost = std::max(rightmost, (int) (last - row));
    }

    if (bottom >= 0)
    {
        fill.firstRow = boxHeight - 1 - (window.top + bottom);
        fill.lastRow = boxHeight - 1 - (window.top + top);
        fill.firstColumn = window.left + leftmost;
        fill.columns = rightmost - leftmost + 1;

        for (auto y = top; y <= bottom; ++y)
            for (auto x = leftmost; x <= rightmost; ++x)
                fill.uploaded.add(coverage.at(x, y));
    }

    enqueue(fill);
}

// A fill joins the batch while one submission can still grant every row of the
// batch at least one unit, and the batch's paint and scratch fit one
// submission; otherwise the batch goes first, and a fill too large for one
// submission runs alone.
void ComputeCanvas::enqueue(Fill& fill)
{
    using CoverageCost::maxStep;

    ++stats.fills;

    if (fill.isEmpty() && fill.how.paints())
        return;

    auto paint = fill.how.paints() ? fillPaintOf(fill) : clipPaintOf(fill);

    if (paint.count == 0)
        return;

    auto coverFuel = (std::int64_t) fill.bounds.size() * (1 + maxStep);
    auto scratch = std::int64_t {0};

    for (auto words: fill.scratchWords)
        scratch += words;

    auto fits = [&](std::int64_t fuel, std::int64_t pixels, std::int64_t words)
    {
        return fuel <= limits.submissionFuel && pixels <= limits.submissionFuel
               && words <= limits.scratchWords;
    };

    if (!fits(coverFuel, paint.count, scratch))
    {
        flush();
        runAlone(fill, paint);
        return;
    }

    if (batch->paints.size() >= batchPaints
        || !fits(batch->coverFuel + coverFuel,
                 batch->paintPixels + paint.count,
                 batch->scratchWords + scratch))
        flush();

    auto& b = *batch;

    if (fill.uploaded.empty())
    {
        auto base = (std::uint32_t) b.coverageWords;
        b.addRows(fill, 0, fill.rows(), base);

        for (auto bound: fill.bounds)
            b.bounds.add(bound);

        b.coverageWords += fill.windowPixels();
        paint.base = base;
    }
    else
    {
        paint.base = (std::uint32_t) b.uploaded.size();

        for (auto word: fill.uploaded)
            b.uploaded.add(word);
    }

    b.coverFuel += coverFuel;
    b.paintPixels += paint.count;
    b.paints.add(paint);
}

void ComputeCanvas::flush() const
{
    auto& b = *batch;

    // Every thin stroke's words are zero again once its resolve has run.
    if (!thinPending)
        sumsUsed = 0;

    if (b.paints.empty())
        return;

    auto uploadStarted = std::chrono::steady_clock::now();
    engine->upload(b.pieces,
                   b.rows,
                   b.scratchWords,
                   b.slots(),
                   b.coverageWords,
                   b.uploaded,
                   b.hairline);
    engine->uploadGradients(b.gradientRecords, b.gradientRamps);
    stats.uploadSeconds += secondsSince(uploadStarted);

    auto painted =
        b.slots() > 0
        && coverRows(*engine, stats, limits, b.bounds, b.paints, b.paintPixels);

    if (!painted)
        paintAll(*engine, stats, limits, b.paints, b.paintPixels);

    stats.paints += b.paints.size();
    b.clear();
}

// A fill's paint: the part of its window in the target's box.
PaintCall ComputeCanvas::fillPaintOf(const Fill& fill) const
{
    auto paint = coverageCallOf(fill);
    auto window = PixelBox {paint.windowLeft,
                            paint.windowTop,
                            paint.windowLeft + paint.windowWidth,
                            paint.windowTop + paint.windowRows};
    paint.target = targetPixels();
    paintBox(paint, intersectBoxes(window, targetBox()));
    return paint;
}

// A clip's paint: its window, and the pixels its slot held other than zero
// before, which it clears; the slot then holds zero outside the window.
PaintCall ComputeCanvas::clipPaintOf(const Fill& fill)
{
    auto paint = coverageCallOf(fill);
    paint.target = {.width = (std::uint32_t) width};
    auto slot = (int) (fill.how.clipBase
                       / std::max<std::int64_t>((std::int64_t) width * height, 1));
    auto& support = slotSupport[slot];
    auto window = PixelBox {};

    if (!fill.isEmpty())
        window = {paint.windowLeft,
                  paint.windowTop,
                  paint.windowLeft + paint.windowWidth,
                  paint.windowTop + paint.windowRows};

    auto area = window;

    if (area == PixelBox {})
        area = support;
    else if (support != PixelBox {})
        area = {std::min(area.left, support.left),
                std::min(area.top, support.top),
                std::max(area.right, support.right),
                std::max(area.bottom, support.bottom)};

    support = window;
    paintBox(paint, area);
    return paint;
}

// A fill beyond one submission: its rows in groups whose scratch fits, then its
// paint in submissions of at most submissionFuel pixels.
void ComputeCanvas::runAlone(Fill& fill, const PaintCall& paint)
{
    if (fill.uploaded.empty())
    {
        for (auto from = 0; from < fill.rows();)
        {
            auto group = Batch {};
            auto to = from;

            while (to < fill.rows()
                   && (to == from
                       || group.scratchWords + fill.scratchWords[to]
                              <= limits.scratchWords))
            {
                group.addRows(fill, to, to + 1, 0);
                ++to;
            }

            auto uploadStarted = std::chrono::steady_clock::now();
            engine->upload(group.pieces,
                           group.rows,
                           group.scratchWords,
                           group.slots(),
                           fill.windowPixels(),
                           {},
                           {});
            stats.uploadSeconds += secondsSince(uploadStarted);

            auto bounds = Vector<double> {};

            for (auto k = from; k < to; ++k)
                bounds.add(fill.bounds[k]);

            coverRows(*engine, stats, limits, bounds, {}, 0);
            from = to;
        }
    }
    else
    {
        auto uploadStarted = std::chrono::steady_clock::now();
        engine->upload({}, {}, 0, 0, 0, fill.uploaded, {});
        stats.uploadSeconds += secondsSince(uploadStarted);
    }

    paintInParts(paint);
}

// One paint in submissions of at most submissionFuel pixels.
void ComputeCanvas::paintInParts(const PaintCall& paint)
{
    for (auto first = std::int64_t {0}; first < paint.count;
         first += limits.submissionFuel)
    {
        auto part = paint;
        part.first = first;
        part.count = std::min(limits.submissionFuel, paint.count - first);
        auto parts = Vector<PaintCall> {};
        parts.add(part);
        paintAll(*engine, stats, limits, parts, part.count);
    }

    ++stats.paints;
}

// A paint that needs no coverage or upload of its own joins the batch, or beyond
// one submission runs alone.
void ComputeCanvas::enqueuePixels(const PaintCall& paint)
{
    if (paint.count == 0)
        return;

    auto& b = *batch;

    if (paint.count > limits.submissionFuel)
    {
        flush();
        paintInParts(paint);
        return;
    }

    if (b.paints.size() >= batchPaints
        || b.paintPixels + paint.count > limits.submissionFuel)
        flush();

    b.paintPixels += paint.count;
    b.paints.add(paint);
}

PixelBox ComputeCanvas::canvasBox() const
{
    return {0, 0, width, height};
}

PixelBox ComputeCanvas::targetBox() const
{
    return layers.empty() ? canvasBox() : layers.back().box;
}

BitmapPlace ComputeCanvas::getPlace() const
{
    return {targetBox(), width, height};
}

ComputeCanvas::TargetPixels ComputeCanvas::targetPixels() const
{
    return layers.empty() ? TargetPixels {.width = (std::uint32_t) width}
                          : pixelsOf(layers.back());
}

ComputeCanvas::TargetPixels ComputeCanvas::pixelsOf(const Layer& layer)
{
    auto layerWidth = (std::uint32_t) (layer.box.right - layer.box.left);
    auto corner =
        (std::uint32_t) layer.box.top * layerWidth + (std::uint32_t) layer.box.left;
    return {layer.surface, 0u - corner, layerWidth};
}

// The smallest free surface that holds `words`, or a new one.
int ComputeCanvas::takeSurface(std::int64_t words)
{
    auto found = -1;

    for (auto i = 1; i < surfaces.size(); ++i)
        if (surfaces[i].isFree && surfaces[i].words >= words
            && (found < 0 || surfaces[i].words < surfaces[found].words))
            found = i;

    if (found < 0)
    {
        constexpr auto smallest = std::uint64_t {1} << 12;
        auto capacity =
            (std::int64_t) std::bit_ceil(std::max((std::uint64_t) words, smallest));
        engine->addSurface(capacity);
        found = surfaces.size();
        surfaces.add({.words = capacity});
    }

    surfaces[found].isFree = false;
    return found;
}

void ComputeCanvas::openLayer(const PixelBox& box)
{
    save();
    release(clipSlot);
    hasClip = false;
    clipSlot = -1;
    clipRect.reset();
    clipExtent = {};
    clipSteps.reset();
    ++stats.layers;

    auto layer = Layer {.box = box};
    auto pixels = (std::int64_t) (box.right - box.left) * (box.bottom - box.top);

    if (pixels > 0)
        layer.surface = takeSurface(pixels);

    layers.add(layer);

    auto clear = PaintCall {};
    clear.kind = PaintKind::clear;
    clear.target = targetPixels();
    clear.count = pixels;
    enqueuePixels(clear);
}

void ComputeCanvas::landLayer(double globalAlpha, BlendMode mode)
{
    auto layer = layers.back();
    layers.erase(layers.end() - 1, layers.end());

    if (layer.surface > 0)
        surfaces[layer.surface].isFree = true;

    auto box = intersectBoxes(layer.box, targetBox());

    if (hasClip)
        box = intersectBoxes(box, slotSupport[clipSlot]);

    if (box == PixelBox {})
        return;

    auto isFaded = (float) globalAlpha < 1.0f;
    auto dependsOnEdges = mode == BlendMode::destinationAtop && !isFaded;
    auto edges = dependsOnEdges
                     ? clipEdgesWithin(intersectBoxes(layer.box, targetBox()))
                     : ClipEdges::hard;

    auto landing = PaintCall {};
    landing.kind = PaintKind::landing;
    landing.target = targetPixels();
    landing.layer = pixelsOf(layer);
    landing.landingAlpha = premultiply(1.0, 1.0, 1.0, globalAlpha).a;
    landing.byLayerRule = landsByLayerRule(mode, isFaded, edges);
    landing.how.blend = blendNumber(mode);
    landing.how.clipBase = baseOf(clipSlot);
    landing.how.clipRule = clipRuleFor(false);
    paintBox(landing, box);
    enqueuePixels(landing);
}

// ClipRegion::getEdgesWithin of the clip so far, drawn again on the CPU: the GPU's
// copy does not say which clips had partial pixels.
ClipEdges ComputeCanvas::clipEdgesWithin(const PixelBox& box) const
{
    auto steps = Vector<const ClipStep*> {};

    for (auto step = clipSteps.get(); step != nullptr; step = step->previous.get())
        steps.add(step);

    auto region = ClipRegion {};

    for (auto i = steps.size() - 1; i >= 0; --i)
        region.intersect(steps[i]->path,
                         steps[i]->rule,
                         BitmapPlace {steps[i]->box, width, height});

    auto clipBox = region.getPixelBox(getPlace()).value_or(PixelBox {});
    return region.getEdgesWithin(intersectBoxes(box, clipBox));
}

// The clip rule of a fill through the clip so far, as ClipRegion applies it: a
// box or fillRect fill rounds down, any other fill too while the clip is a
// rect, and to nearest otherwise.
unsigned ComputeCanvas::clipRuleFor(bool coverageIsBox) const
{
    if (!hasClip)
        return PaintKernel::noClip;

    return coverageIsBox || clipRect ? PaintKernel::clipRoundingDown
                                     : PaintKernel::clipToNearest;
}

void ComputeCanvas::drawPath(const Path& path, FillRule rule, Paint how)
{
    auto started = std::chrono::steady_clock::now();
    auto polygons = flatten(path);
    auto box = boxRouteOf(path, polygons);
    how.clipBase = baseOf(clipSlot);

    if (box)
    {
        auto coverage = clipRect ? rasterizeBoxWindow(*box, *clipRect, width, height)
                                 : rasterizeBoxWindow(*box, width, height);
        stats.edgeSeconds += secondsSince(started);
        how.clipRule = clipRect ? PaintKernel::noClip : clipRuleFor(true);
        coverMask(coverage, how, canvasBox());
        return;
    }

    auto edges = edgesInTarget(std::move(polygons));
    stats.edgeSeconds += secondsSince(started);
    how.clipRule = clipRuleFor(false);
    coverEdges(edges, rule, how, targetBox());
}

// A general path's edges, cut at the sides of the target's box and rounded from its
// corner.
EdgePieces ComputeCanvas::edgesInTarget(Vector<Polygon> polygons) const
{
    auto place = getPlace();

    if (place.isEmpty())
        return {};

    if (!place.isWholeCanvas())
    {
        auto toBox = place.toBitmap();

        for (auto& polygon: polygons)
            for (auto& point: polygon)
                point = toBox.apply(point);
    }

    auto origin = EdgeOrigin {place.box.left, height - place.box.bottom};
    return buildEdgePieces(polygons, place.width(), place.height(), origin);
}

void ComputeCanvas::drawRect(const Rect& rect, Paint how)
{
    auto started = std::chrono::steady_clock::now();
    auto coverage = clipRect
                        ? rasterizeFillRectWindow(rect, *clipRect, width, height)
                        : rasterizeFillRectWindow(rect, width, height);
    stats.edgeSeconds += secondsSince(started);
    how.clipBase = baseOf(clipSlot);
    how.clipRule = clipRect ? PaintKernel::noClip : clipRuleFor(true);
    coverMask(coverage, how, canvasBox());
}

void ComputeCanvas::drawGlyph(const Path& outline,
                              const GlyphStyle& style,
                              Point pen,
                              Paint how)
{
    auto place = getPlace();

    if (place.isEmpty())
        return;

    auto started = std::chrono::steady_clock::now();
    auto origin = glyphOrigin(place.toBitmap().apply(pen), style.size);
    auto edges = buildEdgePieces(
        glyphContours(outline, style, origin), place.width(), place.height());
    stats.edgeSeconds += secondsSince(started);
    how.clipBase = baseOf(clipSlot);
    how.clipRule = clipRuleFor(false);
    coverEdges(edges, FillRule::nonZero, how, place.box);
}

void ComputeCanvas::fill(const Path& path, FillRule rule)
{
    drawPath(path, rule, {});
}

void ComputeCanvas::fillRect(const Rect& rect)
{
    drawRect(rect, {});
}

void ComputeCanvas::drawStroke(const Path& path,
                               const StrokeStyle& style,
                               const Transform& transform,
                               Paint how)
{
    auto place = getPlace();
    auto device = deviceStroke(path, style, transform);

    if (!device || place.isEmpty())
        return;

    if (!device->thin)
        drawPath(device->outline, FillRule::nonZero, how);
    else if (place.isWholeCanvas())
        drawThin(*device, how);
    else if (auto moved =
                 deviceStroke(path, style, place.toBitmap().after(transform)))
        drawThin(*moved, how);
}

void ComputeCanvas::stroke(const Path& path,
                           const StrokeStyle& style,
                           const Transform& transform)
{
    drawStroke(path, style, transform, {});
}

namespace
{
// The contours of a thin stroke's curve ribbons, each filled on its own, as
// Canvas::strokeCoverage splits them.
Vector<Path> ribbonContours(const Path& ribbons)
{
    auto contours = Vector<Path> {};
    auto contour = Path {};

    auto finish = [&]
    {
        if (!contour.isEmpty())
            contours.add(contour);

        contour.clear();
    };

    for (const auto& element: ribbons.getElements())
    {
        const auto& p = element.points;

        switch (element.verb)
        {
            case Verb::move:
                finish();
                contour.moveTo(p[0]);
                break;
            case Verb::line:
                contour.lineTo(p[0]);
                break;
            case Verb::quad:
                contour.quadTo(p[0], p[1]);
                break;
            case Verb::cubic:
                contour.cubicTo(p[0], p[1], p[2]);
                break;
            case Verb::close:
                contour.close();
                break;
        }
    }

    finish();
    return contours;
}

void addPacked(Vector<std::uint32_t>& words, const std::uint16_t* values, int count)
{
    for (auto i = 0; i < count; i += 2)
        words.add((std::uint32_t) values[i]
                  | (i + 1 < count ? (std::uint32_t) values[i + 1] << 16 : 0u));
}

Vector<std::uint32_t> tableWords(const HairlineStroke& hairlines)
{
    auto words = Vector<std::uint32_t> {};
    addPacked(words, hairlines.widthTable.data(), (int) hairlines.widthTable.size());

    while (words.size() < hairlineTableWords)
        words.add(0u);

    return words;
}

void addSegmentRecord(Vector<std::uint32_t>& records,
                      const HairlineSegment& segment,
                      int itemFirst,
                      int itemLast)
{
    auto at = records.size();

    for (auto value: {HairlineWord::segmentKind,
                      (std::uint32_t) segment.yMajor,
                      (std::uint32_t) segment.level,
                      (std::uint32_t) segment.first,
                      (std::uint32_t) segment.last,
                      (std::uint32_t) segment.startColumn,
                      (std::uint32_t) segment.endColumn,
                      (std::uint32_t) segment.origin,
                      (std::uint32_t) segment.centre,
                      (std::uint32_t) segment.stepWhole,
                      (std::uint32_t) segment.stepFraction,
                      (std::uint32_t) segment.slope,
                      (std::uint32_t) segment.halfThickness,
                      (std::uint32_t) segment.start.firstRow})
        records.add(value);

    addPacked(records, segment.start.values.data(), 6);
    records.add((std::uint32_t) segment.end.firstRow);
    addPacked(records, segment.end.values.data(), 6);
    records.add((std::uint32_t) itemFirst);
    records.add((std::uint32_t) itemLast);

    while (records.size() < at + hairlineRecordWords)
        records.add(0u);
}

void addRectangleRecord(Vector<std::uint32_t>& records,
                        const HairlineRectangle& rectangle,
                        int itemFirst,
                        int itemLast)
{
    auto at = records.size();

    for (auto value: {HairlineWord::rectangleKind,
                      0u,
                      0u,
                      (std::uint32_t) rectangle.firstColumn,
                      (std::uint32_t) rectangle.lastColumn,
                      (std::uint32_t) rectangle.firstRow,
                      (std::uint32_t) rectangle.lastRow,
                      (std::uint32_t) rectangle.left,
                      (std::uint32_t) rectangle.top,
                      (std::uint32_t) rectangle.right,
                      (std::uint32_t) rectangle.bottom})
        records.add(value);

    auto values = std::array<std::uint16_t, 9> {};

    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 3; ++column)
            values[(std::size_t) (3 * row + column)] =
                rectangle.values[(std::size_t) row][(std::size_t) column];

    addPacked(records, values.data(), 9);

    while (records.size() < at + HairlineWord::itemFirst)
        records.add(0u);

    records.add((std::uint32_t) itemFirst);
    records.add((std::uint32_t) itemLast);

    while (records.size() < at + hairlineRecordWords)
        records.add(0u);
}

// Whether an x-major segment's band can reach rows [fromRow, toRow) over its
// columns [itemFirst, itemLast): its centre moves one way along them.
bool segmentReaches(const HairlineSegment& segment,
                    int itemFirst,
                    int itemLast,
                    int fromRow,
                    int toRow)
{
    auto a = hairlineCentre(segment, itemFirst - segment.first).row;
    auto b = hairlineCentre(segment, itemLast - 1 - segment.first).row;
    return std::min(a, b) - 2 < toRow && std::max(a, b) + 3 >= fromRow;
}
} // namespace

// A thin stroke's curve ribbon contour, flattened, and its box when it takes
// the box route, as Canvas::rasterize fills it.
struct ComputeCanvas::ThinRibbon
{
    Vector<Polygon> polygons;
    std::optional<SubpixelBox> box;
};

// Canvas::strokeCoverage of a thin stroke, through the clip as ClipRegion::apply
// takes it, the stroke counted from the corner of the target's box. Its window (rows
// from the top) holds every pixel its segments, rectangles and ribbons can reach,
// drawn in bands of rows whose words fit hairlineWords.
void ComputeCanvas::drawThin(const DeviceStroke& stroke, Paint how)
{
    auto started = std::chrono::steady_clock::now();
    auto place = getPlace();
    auto boxWidth = place.width();
    auto boxHeight = place.height();
    auto hairlines = hairlineStroke(stroke.hairlines,
                                    stroke.hairlineWidth,
                                    stroke.capExtension,
                                    boxWidth,
                                    boxHeight);
    ++stats.fills;

    auto minX = std::numeric_limits<double>::infinity();
    auto minY = minX;
    auto maxX = -minX;
    auto maxY = -minX;

    auto include = [&](Point p)
    {
        if (std::isnan(p.x) || std::isnan(p.y))
            return;

        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    };

    for (const auto& line: stroke.hairlines)
        for (auto point: line)
            include(point);

    // A ribbon cut by the top or bottom of the canvas can wind inside right of
    // all its pieces, out to the right edge.
    auto ribbonsCut = false;
    auto ribbons = Vector<ThinRibbon> {};

    for (const auto& contour: ribbonContours(stroke.curveRibbons))
    {
        auto& ribbon = ribbons.create();
        ribbon.polygons = flatten(contour);
        ribbon.box = boxRouteOf(contour, ribbon.polygons);

        for (const auto& polygon: ribbon.polygons)
            for (auto point: polygon)
            {
                include(point);
                ribbonsCut = ribbonsCut || point.y < 0.0 || point.y > boxHeight;
            }
    }

    stats.edgeSeconds += secondsSince(started);
    auto margin = 3.0 + stroke.capExtension;

    if (minX > maxX || place.isEmpty() || maxX + margin < 0.0
        || minX - margin > boxWidth || maxY + margin < 0.0
        || minY - margin > boxHeight)
        return;

    auto inRange = [](double value, int last)
    { return (int) std::clamp(value, 0.0, (double) last); };
    auto left = inRange(std::floor(minX - margin), boxWidth - 1);
    auto right =
        ribbonsCut ? boxWidth - 1 : inRange(std::ceil(maxX + margin), boxWidth - 1);
    auto bottomRow = inRange(std::floor(minY - margin), boxHeight - 1);
    auto topRow = inRange(std::ceil(maxY + margin), boxHeight - 1);

    auto columns = right - left + 1;
    auto rows = topRow - bottomRow + 1;
    auto rowWords = (std::int64_t) hairlineSumWords * columns;

    if (rowWords > limits.hairlineWords)
        throw std::length_error("eacp-canvas-gpu: a thin stroke's row of words "
                                "exceeds CoverageLimits::hairlineWords");

    auto bandRows =
        (int) std::min<std::int64_t>(rows, limits.hairlineWords / rowWords);

    // Room for the whole canvas's words when they fit, so that the strokes of
    // a batch share it.
    if (rowWords * bandRows > sumsCapacity)
    {
        flush();
        sumsCapacity =
            std::min(limits.hairlineWords,
                     std::max(rowWords * bandRows,
                              (std::int64_t) hairlineSumWords * width * height));
        engine->growSums(sumsCapacity);
    }

    how.clipBase = baseOf(clipSlot);
    how.clipRule = clipRuleFor(false);
    auto top = boxHeight - 1 - topRow;

    for (auto bandTop = top; bandTop < top + rows; bandTop += bandRows)
        drawThinBand(ribbons,
                     hairlines,
                     how,
                     left,
                     bandTop,
                     columns,
                     std::min(bandRows, top + rows - bandTop));
}

// One band of a thin stroke's window: its ribbons' coverage added into the
// ribbon sums, its segments' and rectangles' items, then the resolve.
void ComputeCanvas::drawThinBand(const Vector<ThinRibbon>& ribbons,
                                 const HairlineStroke& hairlines,
                                 Paint how,
                                 int left,
                                 int top,
                                 int columns,
                                 int rows)
{
    auto words = (std::int64_t) hairlineSumWords * columns * rows;

    if (sumsUsed + words > sumsCapacity)
        flush();

    auto box = targetBox();
    auto boxWidth = box.right - box.left;
    auto boxHeight = box.bottom - box.top;
    how.sumsBase = (std::uint32_t) sumsUsed;
    how.sumsLeft = box.left + left;
    how.sumsTop = box.top + top;
    how.sumsWidth = columns;
    how.sumsRows = rows;
    sumsUsed += words;
    thinPending = true;

    auto fromRow = boxHeight - top - rows;
    auto toRow = boxHeight - top;
    auto ribbon = how;
    ribbon.mode = PaintKernel::ribbonMode;
    ribbon.clipRule = PaintKernel::noClip;

    for (const auto& shape: ribbons)
    {
        auto started = std::chrono::steady_clock::now();

        if (shape.box)
        {
            auto coverage = rasterizeBoxWindow(*shape.box, boxWidth, boxHeight);
            stats.edgeSeconds += secondsSince(started);
            coverMask(coverage, ribbon, box, fromRow, toRow);
            continue;
        }

        auto edges = buildEdgePieces(shape.polygons, boxWidth, boxHeight);
        stats.edgeSeconds += secondsSince(started);
        coverEdges(edges, FillRule::nonZero, ribbon, box, fromRow, toRow);
    }

    auto planned = std::chrono::steady_clock::now();
    auto prefix = Vector<std::uint32_t> {};
    auto records = Vector<std::uint32_t> {};
    auto items = std::int64_t {0};

    for (const auto& segment: hairlines.segments)
    {
        auto itemFirst = segment.first;
        auto itemLast = segment.last;

        if (segment.yMajor != 0)
        {
            itemFirst = std::max(itemFirst, fromRow);
            itemLast = std::min(itemLast, toRow);
        }

        if (itemLast <= itemFirst
            || (segment.yMajor == 0
                && !segmentReaches(segment, itemFirst, itemLast, fromRow, toRow)))
            continue;

        prefix.add((std::uint32_t) items);
        items += itemLast - itemFirst;
        addSegmentRecord(records, segment, itemFirst, itemLast);
    }

    for (const auto& rectangle: hairlines.rectangles)
    {
        auto itemFirst = std::max(rectangle.top, fromRow);
        auto itemLast = std::min(rectangle.bottom + 1, toRow);

        if (itemLast <= itemFirst)
            continue;

        prefix.add((std::uint32_t) items);
        items += (std::int64_t) (rectangle.right - rectangle.left + 1)
                 * (itemLast - itemFirst);
        addRectangleRecord(records, rectangle, itemFirst, itemLast);
    }

    auto table = tableWords(hairlines);
    stats.planSeconds += secondsSince(planned);

    if (items > 0)
    {
        require(items < (std::int64_t {1} << 32),
                "eacp-canvas-gpu: a thin stroke holds too many items");
        auto block = table;

        for (auto start: prefix)
            block.add(start);

        while (block.size() % 4 != 0)
            block.add(0u);

        for (auto word: records)
            block.add(word);

        auto call = PaintCall {};
        call.kind = PaintKind::hairline;
        call.records = (std::uint32_t) prefix.size();
        call.how = how;
        call.how.sumsLeft = left;
        call.how.sumsTop = top;
        call.boxWidth = boxWidth;
        call.boxHeight = boxHeight;
        call.count = items;
        enqueueHairline(call, block);
    }

    auto paint = PaintCall {};
    paint.how = how;
    paint.how.resolveSums = 1;
    paint.target = targetPixels();
    paintBox(
        paint,
        {how.sumsLeft, how.sumsTop, how.sumsLeft + columns, how.sumsTop + rows});
    enqueueResolve(paint, table);
    thinPending = false;
}

// A thin stroke's items join the batch, in units of hairlineItemCost; beyond
// one submission they run alone, as many as one submission allows at a time.
void ComputeCanvas::enqueueHairline(PaintCall call,
                                    const Vector<std::uint32_t>& block)
{
    auto cost = limits.hairlineItemCost;
    auto& b = *batch;

    if (call.count * cost > limits.submissionFuel)
    {
        flush();
        auto uploadStarted = std::chrono::steady_clock::now();
        engine->upload({}, {}, 0, 0, 0, {}, block);
        stats.uploadSeconds += secondsSince(uploadStarted);
        auto perSubmission = std::max<std::int64_t>(limits.submissionFuel / cost, 1);
        auto total = call.count;

        for (auto first = std::int64_t {0}; first < total; first += perSubmission)
        {
            auto part = call;
            part.base = 0;
            part.first = first;
            part.count = std::min(perSubmission, total - first);
            auto parts = Vector<PaintCall> {};
            parts.add(part);
            paintAll(*engine, stats, limits, parts, part.count * cost);
        }

        ++stats.paints;
        return;
    }

    if (b.paints.size() >= batchPaints
        || b.paintPixels + call.count * cost > limits.submissionFuel)
        flush();

    call.base = (std::uint32_t) b.hairline.size();

    for (auto word: block)
        b.hairline.add(word);

    b.paintPixels += call.count * cost;
    b.paints.add(call);
}

// A thin stroke's resolve and paint, its width table uploaded with it; beyond
// one submission in submissions of at most submissionFuel pixels.
void ComputeCanvas::enqueueResolve(PaintCall paint,
                                   const Vector<std::uint32_t>& table)
{
    auto& b = *batch;

    if (paint.count > limits.submissionFuel)
    {
        flush();
        auto uploadStarted = std::chrono::steady_clock::now();
        engine->upload({}, {}, 0, 0, 0, {}, table);
        stats.uploadSeconds += secondsSince(uploadStarted);
        paint.how.tableBase = 0;
        paintInParts(paint);
        return;
    }

    if (b.paints.size() >= batchPaints
        || b.paintPixels + paint.count > limits.submissionFuel)
        flush();

    paint.how.tableBase = (std::uint32_t) b.hairline.size();

    for (auto word: table)
        b.hairline.add(word);

    b.paintPixels += paint.count;
    b.paints.add(paint);
}

void ComputeCanvas::fillGlyph(const Path& outline,
                              const GlyphStyle& style,
                              Point pen)
{
    drawGlyph(outline, style, pen, {});
}

// ClipRegion::intersect: while every clip is an axis-aligned box the clip is
// their intersection, a rect, whose fillRect coverage replaces the clip;
// otherwise the clip is multiplied by the path's coverage to nearest.
void ComputeCanvas::clip(const Path& path, FillRule rule)
{
    auto started = std::chrono::steady_clock::now();
    auto polygons = flatten(path);
    auto box = boxRouteOf(path, polygons);
    auto source = clipSlot;
    auto slot = clipSlot;

    // A slot no saved clip shares is written in place; otherwise a free one.
    if (clipSlot < 0 || slotUses[clipSlot] > 1)
    {
        slot = freeSlot();

        if (slot < 0)
        {
            spillSaved(clipSlot);
            slot = clipSlot;
        }
        else
        {
            ++slotUses[slot];
            release(clipSlot);
        }
    }

    clipSlot = slot;
    clipSteps = std::make_shared<const ClipStep>(
        ClipStep {path, rule, targetBox(), clipSteps});
    auto how =
        Paint {.mode = hasClip ? PaintKernel::clipMode : PaintKernel::setClipMode,
               .clipBase = baseOf(slot),
               .sourceClipBase = baseOf(source)};

    if (box)
        clipExtent.addBox(clipBoundsOf(polygons[0]));
    else
        clipExtent.addPath(polygons);

    if (box && (!hasClip || clipRect))
    {
        clipRect = clipExtent.getBoxes();
        auto coverage = rasterizeFillRectWindow(*clipRect, width, height);
        stats.edgeSeconds += secondsSince(started);
        hasClip = true;
        coverMask(coverage,
                  {.mode = PaintKernel::setClipMode, .clipBase = baseOf(slot)},
                  canvasBox());
        return;
    }

    clipRect.reset();
    hasClip = true;

    if (box)
    {
        auto coverage = rasterizeBoxWindow(*box, width, height);
        stats.edgeSeconds += secondsSince(started);
        coverMask(coverage, how, canvasBox());
        return;
    }

    auto edges = edgesInTarget(std::move(polygons));
    stats.edgeSeconds += secondsSince(started);
    coverEdges(edges, rule, how, targetBox());
}

void ComputeCanvas::save()
{
    savedClips.add({.hasClip = hasClip,
                    .slot = clipSlot,
                    .rect = clipRect,
                    .extent = clipExtent,
                    .steps = clipSteps});

    if (clipSlot >= 0)
        ++slotUses[clipSlot];
}

void ComputeCanvas::restore()
{
    if (savedClips.empty())
        return;

    auto saved = std::move(savedClips.back());
    savedClips.erase(savedClips.end() - 1, savedClips.end());
    release(clipSlot);
    clipSlot = saved.slot;
    hasClip = saved.hasClip;
    clipRect = saved.rect;
    clipExtent = saved.extent;
    clipSteps = saved.steps;

    if (!saved.words)
        return;

    clipSlot = freeSlot();
    require(clipSlot >= 0, "eacp-canvas-gpu: no clip slot to restore into");
    ++slotUses[clipSlot];
    flush();
    engine->writeClip(clipSlot, *saved.words);
    slotSupport[clipSlot] = canvasBox();
}

std::uint32_t ComputeCanvas::baseOf(int slot) const
{
    return slot < 0 ? 0u : (std::uint32_t) ((std::int64_t) slot * width * height);
}

void ComputeCanvas::release(int slot)
{
    if (slot >= 0)
        --slotUses[slot];
}

// A slot no clip uses: an unused one, else a new one while the slots stay
// within maxSlots, else the oldest saved slot other than the current clip's,
// read back to the CPU; -1 when only the current clip's slot is in use.
int ComputeCanvas::freeSlot()
{
    for (auto slot = 0; slot < slotUses.size(); ++slot)
        if (slotUses[slot] == 0)
            return slot;

    if (slotUses.size() < maxSlots)
    {
        auto slot = slotUses.size();
        flush();
        slotUses.resize(std::min(maxSlots, 2 * slot), 0);
        slotSupport.resize(slotUses.size(), PixelBox {});
        engine->growClip(slotUses.size());
        stats.clipSlots = slotUses.size();
        return slot;
    }

    for (const auto& saved: savedClips)
        if (saved.slot >= 0 && saved.slot != clipSlot)
        {
            auto slot = saved.slot;
            spillSaved(slot);
            return slot;
        }

    return -1;
}

// Moves every saved clip in `slot` to the CPU.
void ComputeCanvas::spillSaved(int slot)
{
    flush();
    auto words = engine->readClip(slot);
    ++stats.clipSpills;

    for (auto& saved: savedClips)
        if (saved.slot == slot)
        {
            saved.slot = -1;
            saved.words = words;
            --slotUses[slot];
        }
}

GradientPaint ComputeCanvas::gradientPaint(double globalAlpha, BlendMode mode) const
{
    auto place = getPlace();
    auto clipBox = clipExtent.getPixelBox(place.box, height);

    if (clipBox)
        clipBox = place.toBitmap(*clipBox);

    return {.clipBox = clipBox,
            .clipped = hasClip,
            .globalAlpha = globalAlpha,
            .mode = mode};
}

// A gradient joins the batch like a fill, its pixels costing pixelCost each;
// beyond one submission it runs alone in planGradientSubmissions' ranges.
void ComputeCanvas::drawGradient(const GradientDraw& draw)
{
    auto pixels = (std::int64_t) (draw.rect.right - draw.rect.left)
                  * (draw.rect.bottom - draw.rect.top);
    ++stats.gradients;

    if (pixels <= 0)
        return;

    auto box = targetBox();
    auto call = PaintCall {};
    call.kind = PaintKind::gradient;
    call.target = targetPixels();
    call.how.clipBase = baseOf(clipSlot) + (std::uint32_t) box.top * width
                        + (std::uint32_t) box.left;
    call.how.blend = draw.record[GradientRecord::blend];
    call.rectLeft = draw.rect.left;
    call.rectTop = draw.rect.top;
    call.rectWidth = draw.rect.right - draw.rect.left;
    call.count = pixels;

    auto& b = *batch;
    auto cost = draw.pixelCost;

    auto rampsWith = [&](Vector<std::uint32_t> ramps)
    {
        if (ramps.empty())
            ramps = gradientDitherWordsOf();

        auto at = (std::uint32_t) ramps.size();

        for (auto word: draw.ramp)
            ramps.add(word);

        return std::pair {ramps, at};
    };

    if (pixels * cost > limits.submissionFuel)
    {
        flush();
        auto [ramps, at] = rampsWith({});
        auto record = draw.record;
        record[GradientRecord::rampBase] = at;
        auto uploadStarted = std::chrono::steady_clock::now();
        engine->uploadGradients(record, ramps);
        stats.uploadSeconds += secondsSince(uploadStarted);

        for (const auto& range: planGradientSubmissions(draw, limits))
        {
            auto part = call;
            part.first = range.first;
            part.count = range.count;
            auto parts = Vector<PaintCall> {};
            parts.add(part);
            paintAll(*engine, stats, limits, parts, part.count * cost);
        }

        ++stats.paints;
        return;
    }

    if (b.paints.size() >= batchPaints
        || b.paintPixels + pixels * cost > limits.submissionFuel
        || b.gradientRamps.size() + draw.ramp.size() > gradientRampWords)
        flush();

    auto [ramps, at] = rampsWith(std::move(b.gradientRamps));
    b.gradientRamps = std::move(ramps);
    call.base = (std::uint32_t) b.gradientRecords.size();

    for (auto i = 0; i < draw.record.size(); ++i)
        b.gradientRecords.add(i == GradientRecord::rampBase ? at : draw.record[i]);

    b.paintPixels += pixels * cost;
    b.paints.add(call);
}

Vector<std::uint32_t> ComputeCanvas::readPixels() const
{
    flush();
    return engine->readTarget();
}

Mask ComputeCanvas::getMask() const
{
    auto mask = Mask {width, height};
    auto words = readPixels();

    for (auto i = 0; i < mask.pixels.size(); ++i)
        mask.pixels[i] = (std::uint8_t) words[i];

    return mask;
}

ComputeColorCanvas::ComputeColorCanvas(int width,
                                       int height,
                                       Backend backend,
                                       CoverageLimits limits)
    : canvas(width, height, backend, limits)
{
}

void ComputeColorCanvas::setFillColor(double red,
                                      double green,
                                      double blue,
                                      double alpha)
{
    state.fill = {red, green, blue, alpha};
}

void ComputeColorCanvas::setStrokeColor(double red,
                                        double green,
                                        double blue,
                                        double alpha)
{
    state.stroke = {red, green, blue, alpha};
}

void ComputeColorCanvas::setAlpha(double alpha)
{
    state.globalAlpha = alpha;
}

void ComputeColorCanvas::setBlendMode(BlendMode mode)
{
    state.mode = mode;
}

// The colour premultiplied once on the CPU, as ColorCanvas does, and packed
// red in the low byte.
ComputeCanvas::Paint ComputeColorCanvas::paint(const Ink& ink) const
{
    auto source =
        premultiply(ink.red, ink.green, ink.blue, ink.alpha * state.globalAlpha);
    return {.mode = PaintKernel::colorMode,
            .color = (std::uint32_t) source.r | ((std::uint32_t) source.g << 8)
                     | ((std::uint32_t) source.b << 16)
                     | ((std::uint32_t) source.a << 24),
            .blend = blendNumber(state.mode)};
}

void ComputeColorCanvas::fill(const Path& path, FillRule rule)
{
    canvas.drawPath(path, rule, paint(state.fill));
}

void ComputeColorCanvas::fillRect(const Rect& rect)
{
    canvas.drawRect(rect, paint(state.fill));
}

void ComputeColorCanvas::stroke(const Path& path,
                                const StrokeStyle& style,
                                const Transform& transform)
{
    canvas.drawStroke(path, style, transform, paint(state.stroke));
}

void ComputeColorCanvas::fillGlyph(const Path& outline,
                                   const GlyphStyle& style,
                                   Point pen)
{
    auto inked = style;
    inked.smoothingLevel =
        smoothingLevelOf(state.fill.red, state.fill.green, state.fill.blue);
    canvas.drawGlyph(outline, inked, pen, paint(state.fill));
}

namespace
{
bool drawPrepared(ComputeCanvas& canvas,
                  const PreparedGradient& prepared,
                  void (ComputeCanvas::*draw)(const GradientDraw&))
{
    if (prepared.status == PreparedGradient::Status::unsupported)
        return false;

    if (prepared.status == PreparedGradient::Status::draws)
        (canvas.*draw)(prepared.draw);

    return true;
}
} // namespace

bool ComputeColorCanvas::drawLinearGradient(const Vector<GradientStop>& stops,
                                            Point start,
                                            Point end,
                                            GradientExtent extent,
                                            const Transform& transform)
{
    auto place = canvas.getPlace();

    if (place.isEmpty())
        return true;

    auto prepared =
        prepareLinearGradient(stops,
                              start,
                              end,
                              extent,
                              place.toBitmap().after(transform),
                              canvas.gradientPaint(state.globalAlpha, state.mode),
                              place.width(),
                              place.height());
    return drawPrepared(canvas, prepared, &ComputeCanvas::drawGradient);
}

bool ComputeColorCanvas::drawRadialGradient(const Vector<GradientStop>& stops,
                                            Point startCentre,
                                            double startRadius,
                                            Point endCentre,
                                            double endRadius,
                                            GradientExtent extent,
                                            const Transform& transform)
{
    auto place = canvas.getPlace();

    if (place.isEmpty())
        return true;

    auto prepared =
        prepareRadialGradient(stops,
                              startCentre,
                              startRadius,
                              endCentre,
                              endRadius,
                              extent,
                              place.toBitmap().after(transform),
                              canvas.gradientPaint(state.globalAlpha, state.mode),
                              place.width(),
                              place.height());
    return drawPrepared(canvas, prepared, &ComputeCanvas::drawGradient);
}

void ComputeColorCanvas::clip(const Path& path, FillRule rule)
{
    canvas.clip(path, rule);
}

void ComputeColorCanvas::save()
{
    canvas.save();
    savedStates.add(state);
}

void ComputeColorCanvas::restore()
{
    if (savedStates.empty())
        return;

    canvas.restore();
    state = savedStates.back();
    savedStates.erase(savedStates.end() - 1, savedStates.end());
}

void ComputeColorCanvas::beginLayer()
{
    openLayer(layerArea());
}

void ComputeColorCanvas::beginLayer(const Rect& rect)
{
    auto area = layerArea();
    openLayer(intersectBoxes(wholePixelsOf(rect, area, canvas.height), area));
}

PixelBox ComputeColorCanvas::layerArea() const
{
    return canvas.clipExtent.getPixelBox(canvas.targetBox(), canvas.height)
        .value_or(PixelBox {});
}

void ComputeColorCanvas::openLayer(const PixelBox& box)
{
    savedStates.add(state);
    canvas.openLayer(box);
    state.globalAlpha = 1.0;
    state.mode = BlendMode::normal;
}

void ComputeColorCanvas::endLayer()
{
    restore();

    if (!canvas.layers.empty())
        canvas.landLayer(state.globalAlpha, state.mode);
}

ColorBitmap ComputeColorCanvas::getBitmap() const
{
    auto bitmap = ColorBitmap {canvas.width, canvas.height};
    auto words = canvas.readPixels();

    for (auto i = 0; i < bitmap.pixels.size(); ++i)
        bitmap.pixels[i] = {(std::uint8_t) words[i],
                            (std::uint8_t) (words[i] >> 8),
                            (std::uint8_t) (words[i] >> 16),
                            (std::uint8_t) (words[i] >> 24)};

    return bitmap;
}

const CoverageStatistics& ComputeColorCanvas::statistics() const
{
    return canvas.statistics();
}
} // namespace eacp::CanvasGPU
