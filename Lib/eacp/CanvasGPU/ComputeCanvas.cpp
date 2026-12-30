#include "ComputeCanvas.h"
#include "CanvasDisplay.h"
#include "CoverageKernels.h"
#include "Elapsed.h"
#include "GradientKernels.h"
#include "ImageKernels.h"
#include "LayerKernels.h"
#include "MaskKernels.h"
#include "ShadowKernels.h"
#include "SubmissionQueue.h"

#include <eacp/Canvas/ImageCaster.h>
#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <algorithm>
#include <bit>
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
    landing,
    image,
    transformedImage,
    rowBlur,
    columnBlur,
    firstReduction,
    secondReduction,
    clearCoverage,
    maskCopy,
    textureSample,
    premultipliedSample,
    transformedTextureSample,
    transformedPremultipliedSample
};

enum class BlurSource
{
    layer,
    clip,
    uploaded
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
// the kernel's coverage or a rectangle's uploaded lineWords at `base`.
// A gradient: that rectangle, counted in the target's own box, its record at word
// `base` of the gradient records.
// A hairline: the kernel's items [first, first + count) of a thin stroke's block at
// `base`, into the window's words of `how`, all counted in the target's own box,
// boxWidth by boxHeight.
// A clear: the target's words [first, first + count).
// A landing: `layer` onto the target by `how`'s blend, through its clip.
// An image, transformed or not: blended as a landing, the window its pixel box, its
// plan's words from uploaded word `base` on, its samples from word `samplesBase` of the
// uploaded or the coverage words on.
// A blur: `blur`'s output words [first, first + count), the rows' source being
// `layer`, the clip buffer or the uploaded words, which also hold the weights.
// A reduction: `reduction`'s output words [first, first + count), among the coverage
// words.
// A clear of coverage: the coverage words [first, first + count).
// A mask copy: texels [first, first + count) of the MaskPlan whose `records` start at
// uploaded word `base`, from `texture`.
// A texture sample, premultiplied or not: the same, each texel a pixel that `sampling`
// places in `texture`.
struct ComputeCanvas::PaintCall
{
    PaintKind kind = PaintKind::coverage;
    TargetPixels target;
    TargetPixels layer;
    BlurPass blur;
    BlurSource blurSource = BlurSource::layer;
    ReductionPass reduction;
    unsigned landingAlpha = 255;
    bool byLayerRule = false;
    std::uint32_t samplesBase = 0;
    int samplesAcross = 0;
    bool samplesAreStraight = false;
    int boxWidth = 0;
    int boxHeight = 0;
    std::uint32_t records = 0;
    const GPU::Texture* texture = nullptr;
    PixelSampling sampling;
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

// An image or its shadow joins a submission while the uploaded words stay within
// these.
constexpr std::int64_t batchImageWords = std::int64_t {1} << 24;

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
void setPaint(Kernel& kernel, const PaintCall& paint, std::int64_t first)
{
    kernel.firstPixel = (unsigned) first;
    kernel.pixelCount = (unsigned) (paint.first + paint.count);
    kernel.canvasWidth = paint.how.clipWidth;
    kernel.rectLeft = (unsigned) paint.rectLeft;
    kernel.rectTop = (unsigned) paint.rectTop;
    kernel.rectWidth = (unsigned) std::max(paint.rectWidth, 1);
    kernel.windowLeft = (unsigned) paint.windowLeft;
    kernel.windowTop = (unsigned) paint.windowTop;
    kernel.windowWidth = (unsigned) paint.windowWidth;
    kernel.windowRows = (unsigned) paint.windowRows;
    kernel.coverageBase = paint.base;
    kernel.coverageIsLines = paint.uploaded ? 1u : 0u;
    kernel.mode = paint.how.mode;
    kernel.clipRule = paint.how.clipRule;
    kernel.color = paint.how.color;
    kernel.blend = paint.how.blend;
    kernel.clipBase = paint.how.clipBase;
    kernel.sourceClipBase = paint.how.mode == PaintKernel::clipMode
                                ? paint.how.sourceClipBase
                                : paint.how.clipBase;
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
                 std::int64_t first)
{
    kernel.firstPixel = (unsigned) first;
    kernel.pixelCount = (unsigned) (call.first + call.count);
    kernel.canvasWidth = call.how.clipWidth;
    kernel.rectLeft = (unsigned) call.rectLeft;
    kernel.rectTop = (unsigned) call.rectTop;
    kernel.rectWidth = (unsigned) std::max(call.rectWidth, 1);
    kernel.record = call.base;
    kernel.clipBase = call.how.clipBase;
    kernel.targetBase = call.target.base;
    kernel.targetWidth = call.target.width;
}

void setClear(ClearKernel& kernel, const PaintCall& call, std::int64_t first)
{
    kernel.firstPixel = (unsigned) first;
    kernel.pixelCount = (unsigned) (call.first + call.count);
}

template <typename Kernel>
void setBlendThroughClip(Kernel& kernel, const PaintCall& call, std::int64_t first)
{
    kernel.firstPixel = (unsigned) first;
    kernel.pixelCount = (unsigned) (call.first + call.count);
    kernel.rectLeft = (unsigned) call.rectLeft;
    kernel.rectTop = (unsigned) call.rectTop;
    kernel.rectWidth = (unsigned) std::max(call.rectWidth, 1);
    kernel.clipped = call.how.clipRule == PaintKernel::noClip ? 0u : 1u;
    kernel.clipBase = call.how.clipBase;
    kernel.clipWidth = call.how.clipWidth;
    kernel.targetBase = call.target.base;
    kernel.targetWidth = call.target.width;
    kernel.alpha = call.landingAlpha;
    kernel.blend = call.how.blend;
    kernel.byLayerRule = call.byLayerRule ? 1u : 0u;
}

void setLanding(LandingKernelBase& kernel, const PaintCall& call, std::int64_t first)
{
    setBlendThroughClip(kernel, call, first);
    kernel.layerBase = call.layer.base;
    kernel.layerWidth = call.layer.width;
}

void setImage(ImageKernelBase& kernel, const PaintCall& call, std::int64_t first)
{
    setBlendThroughClip(kernel, call, first);
    kernel.imageBase = call.base;
    kernel.imageLeft = (unsigned) call.windowLeft;
    kernel.imageTop = (unsigned) call.windowTop;
    kernel.imageWidth = (unsigned) call.windowWidth;
    kernel.imageHeight = (unsigned) call.windowRows;
    kernel.samplesBase = call.samplesBase;
    kernel.samplesAcross = (unsigned) call.samplesAcross;
    kernel.samplesAreStraight = call.samplesAreStraight ? 1u : 0u;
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

bool isBasicImage(const PaintCall& call)
{
    return call.kind == PaintKind::image && !hasAdvancedBlend(call);
}

bool isAdvancedImage(const PaintCall& call)
{
    return call.kind == PaintKind::image && hasAdvancedBlend(call);
}

bool isBasicTransformedImage(const PaintCall& call)
{
    return call.kind == PaintKind::transformedImage && !hasAdvancedBlend(call);
}

bool isAdvancedTransformedImage(const PaintCall& call)
{
    return call.kind == PaintKind::transformedImage && hasAdvancedBlend(call);
}

bool isClear(const PaintCall& call)
{
    return call.kind == PaintKind::clear || call.kind == PaintKind::clearCoverage;
}

bool isMaskCopy(const PaintCall& call)
{
    return call.kind == PaintKind::maskCopy;
}

bool isTextureSample(const PaintCall& call)
{
    return call.kind == PaintKind::textureSample;
}

bool isPremultipliedSample(const PaintCall& call)
{
    return call.kind == PaintKind::premultipliedSample;
}

bool isTransformedTextureSample(const PaintCall& call)
{
    return call.kind == PaintKind::transformedTextureSample;
}

bool isTransformedPremultipliedSample(const PaintCall& call)
{
    return call.kind == PaintKind::transformedPremultipliedSample;
}

bool isRowBlur(const PaintCall& call)
{
    return call.kind == PaintKind::rowBlur;
}

bool isColumnBlur(const PaintCall& call)
{
    return call.kind == PaintKind::columnBlur;
}

bool isFirstReduction(const PaintCall& call)
{
    return call.kind == PaintKind::firstReduction;
}

bool isSecondReduction(const PaintCall& call)
{
    return call.kind == PaintKind::secondReduction;
}
} // namespace

// The coverage of one submission: the slots it runs and the fuel each may spend, as
// the kernel's items, every slot's work bound before it, the pixels painted with it
// and the upload that holds the rows' state.
struct GrantedRows
{
    std::int64_t grantOf(int item) const { return items[2 * item + 1]; }

    Vector<std::uint32_t> items;
    Vector<double> bounds;
    std::int64_t paintPixels = 0;
    std::int64_t state = 0;
};

struct ComputeCanvas::Engine
{
    virtual ~Engine() = default;

    // The rows of the next submissions, their state zeroed, the coverage words
    // they write (kept from earlier submissions when it does not grow), the
    // words uploaded from the CPU and thin strokes' blocks (kept when
    // there are none).
    virtual void upload(const Vector<std::int32_t>& pieces,
                        const Vector<std::uint32_t>& rows,
                        std::int64_t scratchWords,
                        int slots,
                        std::int64_t coverageWords,
                        const Vector<std::uint32_t>& uploaded,
                        const Vector<std::uint32_t>& hairline) = 0;

    // Whether a submission can be left running.
    virtual bool runsAhead() const { return false; }

    // Whether a paint may copy masks from a texture.
    virtual bool readsTextures() const { return false; }

    // One submission: the coverage kernel over `items`, then every paint in
    // order. Waits for it and returns its seconds, commit to completion; or where
    // the engine runs ahead and `waits` is not asked for, returns zero at once.
    virtual double submit(const Vector<std::uint32_t>& items,
                          const Vector<PaintCall>& paints,
                          bool waits) = 0;

    // Waits for every submission so far.
    virtual void finish() {}

    // Uploads of row state are numbered; those before the last are held for a while.
    virtual std::int64_t lastState() const { return 0; }
    virtual bool holdsState(std::int64_t) const { return true; }
    virtual Vector<std::int32_t> readState(std::int64_t upload, int slots) = 0;

    // Gradient records and ramps (the dither ranks first) for the next
    // submissions; kept when there are no records.
    virtual void uploadGradients(const Vector<std::uint32_t>& records,
                                 const Vector<std::uint32_t>& ramps) = 0;

    // Thin strokes' window words, replaced by `words` zeros.
    virtual void growSums(std::int64_t words) = 0;

    // The clip buffer: grown to `words`, keeping those it had and the others zero,
    // or some of its words read or written.
    virtual void growClip(std::int64_t words) = 0;
    virtual Vector<std::uint32_t> readClip(std::int64_t first, int count) = 0;
    virtual void writeClip(std::int64_t first,
                           const Vector<std::uint32_t>& words) = 0;

    // The next surface, for a layer's pixels; the canvas is surface 0.
    virtual void addSurface(std::int64_t words) = 0;
    virtual Vector<std::uint32_t> readTarget() = 0;

    // The canvas's pixels on GPU::Device::shared(), as of the call.
    virtual const GPU::Buffer& targetBuffer() = 0;

    // Waits for the GPU that finish and readTarget did not ask for.
    virtual int blockingWaits() const { return 0; }

    // GPU seconds the API reported for the submissions seen to finish.
    virtual double gpuSeconds() const { return 0; }

    CanvasDisplay display;

    // Submissions of rows left running, whose state is still to be checked.
    Vector<GrantedRows> unchecked;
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
                  const Vector<PaintCall>& paints,
                  bool) override
    {
        auto started = Time::Instant::now();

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

    Vector<std::int32_t> readState(std::int64_t, int) override { return state; }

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

    void growClip(std::int64_t words) override { clip.resize((int) words, 0u); }

    Vector<std::uint32_t> readClip(std::int64_t first, int count) override
    {
        auto words = Vector<std::uint32_t> {};

        for (auto i = 0; i < count; ++i)
            words.add(clip[(int) first + i]);

        return words;
    }

    void writeClip(std::int64_t first, const Vector<std::uint32_t>& words) override
    {
        for (auto i = 0; i < words.size(); ++i)
            clip[(int) first + i] = words[i];
    }

    void addSurface(std::int64_t words) override
    {
        surfaces.create().resize((int) words, 0u);
    }

    Vector<std::uint32_t> readTarget() override { return surfaces[0]; }

    const GPU::Buffer& targetBuffer() override
    {
        auto& device = GPU::Device::shared();
        const auto& words = surfaces[0];

        uploadedTarget.emplace(
            words.empty() ? device.makeBuffer(4)
                          : device.makeBuffer(words, GPU::BufferUsage::Storage));
        return *uploadedTarget;
    }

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
            case PaintKind::image:
                if (isAdvancedImage(paint))
                    runImage(made(advancedImage), paint);
                else
                    runImage(made(basicImage), paint);
                break;
            case PaintKind::transformedImage:
                if (isAdvancedTransformedImage(paint))
                    runImage(made(advancedTransformedImage), paint);
                else
                    runImage(made(basicTransformedImage), paint);
                break;
            case PaintKind::rowBlur:
                runRowBlur(made(rowBlur), paint);
                break;
            case PaintKind::columnBlur:
                runColumnBlur(made(columnBlur), paint);
                break;
            case PaintKind::firstReduction:
                runReduction(made(firstReduction), paint);
                break;
            case PaintKind::secondReduction:
                runReduction(made(secondReduction), paint);
                break;
            case PaintKind::clearCoverage:
            case PaintKind::maskCopy:
            case PaintKind::textureSample:
            case PaintKind::premultipliedSample:
            case PaintKind::transformedTextureSample:
            case PaintKind::transformedPremultipliedSample:
                throw std::logic_error(
                    "eacp-canvas-gpu: the executor reads no textures");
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

    void runRowBlur(Painter<RowBlurKernel>& painter, const PaintCall& paint)
    {
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(painter.kernel.source, constSpanOf(blurSourceOf(paint)));
        runBlur(painter, bindings, paint);
    }

    const Vector<std::uint32_t>& blurSourceOf(const PaintCall& paint) const
    {
        switch (paint.blurSource)
        {
            case BlurSource::clip:
                return clip;
            case BlurSource::uploaded:
                return uploaded;
            case BlurSource::layer:
                break;
        }

        return surfaces[paint.layer.surface];
    }

    void runColumnBlur(Painter<ColumnBlurKernel>& painter, const PaintCall& paint)
    {
        auto bindings = GPU::CpuCompute::Bindings {};
        runBlur(painter, bindings, paint);
    }

    template <typename Kernel>
    void runBlur(Painter<Kernel>& painter,
                 GPU::CpuCompute::Bindings& bindings,
                 const PaintCall& paint)
    {
        bindings.set(painter.kernel.weights, constSpanOf(uploaded));
        bindings.set(painter.kernel.coverage, spanOf(coverage));

        auto dispatch = [&](std::int64_t first, int threads)
        {
            painter.kernel.setPass(paint.blur, first, paint.first + paint.count);
            painter.executor.dispatch(bindings, threads);
        };
        inDispatches(paint, dispatch);
    }

    template <typename Kernel>
    void runReduction(Painter<Kernel>& painter, const PaintCall& paint)
    {
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(painter.kernel.uploaded, constSpanOf(uploaded));
        bindings.set(painter.kernel.reduced, spanOf(coverage));

        auto dispatch = [&](std::int64_t first, int threads)
        {
            painter.kernel.setPass(
                paint.reduction, first, paint.first + paint.count);
            painter.executor.dispatch(bindings, threads);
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
            setLanding(kernel, paint, first);
            painter.executor.dispatch(bindings, threads);
        };
        inDispatches(paint, dispatch);
    }

    template <typename Kernel>
    void runImage(Painter<Kernel>& painter, const PaintCall& paint)
    {
        auto& kernel = painter.kernel;
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(kernel.image, constSpanOf(uploaded));
        bindings.set(kernel.samples,
                     paint.uploaded ? constSpanOf(uploaded) : constSpanOf(coverage));
        bindings.set(kernel.clip, constSpanOf(clip));
        bindings.set(kernel.target, spanOf(surfaces[paint.target.surface]));

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setImage(kernel, paint, first);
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
            setPaint(kernel, paint, first);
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
            setGradient(kernel, paint, first);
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
    std::unique_ptr<Painter<ImageKernel>> basicImage;
    std::unique_ptr<Painter<AdvancedImageKernel>> advancedImage;
    std::unique_ptr<Painter<TransformedImageKernel>> basicTransformedImage;
    std::unique_ptr<Painter<AdvancedTransformedImageKernel>>
        advancedTransformedImage;
    std::unique_ptr<Painter<RowBlurKernel>> rowBlur;
    std::unique_ptr<Painter<ColumnBlurKernel>> columnBlur;
    std::unique_ptr<Painter<FirstReductionKernel>> firstReduction;
    std::unique_ptr<Painter<SecondReductionKernel>> secondReduction;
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
    std::optional<GPU::Buffer> uploadedTarget;
};

// One set for all the canvases of a device, freed with the last of them. A kernel
// keeps what the last dispatch set: set every member before each dispatch.
struct DeviceKernels
{
    explicit DeviceKernels(GPU::Device& deviceToUse)
        : device(deviceToUse)
        , generation(device.backendGeneration())
    {
        coverage.prepare(device);
        paint.prepare(device);
        gradient.prepare(device);
        hairline.prepare(device);
    }

    // On the device's owning thread.
    static std::shared_ptr<DeviceKernels> of(GPU::Device& device);

    void prepareFor(const Vector<PaintCall>& paints)
    {
        auto prepareIf = [&](auto& kernel, bool (*isDrawnBy)(const PaintCall&))
        {
            if (!kernel && std::any_of(paints.begin(), paints.end(), isDrawnBy))
                kernel.emplace().prepare(device);
        };
        prepareIf(advancedPaint, isAdvancedPaint);
        prepareIf(advancedGradient, isAdvancedGradient);
        prepareIf(clear, isClear);
        prepareIf(landing, isBasicLanding);
        prepareIf(advancedLanding, isAdvancedLanding);
        prepareIf(image, isBasicImage);
        prepareIf(advancedImage, isAdvancedImage);
        prepareIf(transformedImage, isBasicTransformedImage);
        prepareIf(advancedTransformedImage, isAdvancedTransformedImage);
        prepareIf(rowBlur, isRowBlur);
        prepareIf(columnBlur, isColumnBlur);
        prepareIf(firstReduction, isFirstReduction);
        prepareIf(secondReduction, isSecondReduction);
        prepareIf(maskCopy, isMaskCopy);
        prepareIf(textureSample, isTextureSample);
        prepareIf(premultipliedSample, isPremultipliedSample);
        prepareIf(transformedTextureSample, isTransformedTextureSample);
        prepareIf(transformedPremultipliedSample, isTransformedPremultipliedSample);
    }

    GPU::Device& device;
    std::uint64_t generation;
    CoverageKernel coverage;
    PaintKernel paint;
    std::optional<AdvancedPaintKernel> advancedPaint;
    GradientKernel gradient;
    std::optional<AdvancedGradientKernel> advancedGradient;
    std::optional<ClearKernel> clear;
    std::optional<LandingKernel> landing;
    std::optional<AdvancedLandingKernel> advancedLanding;
    std::optional<ImageKernel> image;
    std::optional<AdvancedImageKernel> advancedImage;
    std::optional<TransformedImageKernel> transformedImage;
    std::optional<AdvancedTransformedImageKernel> advancedTransformedImage;
    std::optional<RowBlurKernel> rowBlur;
    std::optional<ColumnBlurKernel> columnBlur;
    std::optional<FirstReductionKernel> firstReduction;
    std::optional<SecondReductionKernel> secondReduction;
    std::optional<MaskCopyKernel> maskCopy;
    std::optional<TextureSampleKernel> textureSample;
    std::optional<PremultipliedSampleKernel> premultipliedSample;
    std::optional<TransformedTextureSampleKernel> transformedTextureSample;
    std::optional<TransformedPremultipliedSampleKernel>
        transformedPremultipliedSample;
    HairlineKernel hairline;
};

struct KernelsInUse
{
    std::weak_ptr<DeviceKernels> kernels;
};

std::shared_ptr<DeviceKernels> DeviceKernels::of(GPU::Device& device)
{
    auto& inUse = device.perDevice<KernelsInUse>();
    auto kernels = inUse.kernels.lock();

    if (kernels == nullptr || kernels->generation != device.backendGeneration())
    {
        kernels = std::make_shared<DeviceKernels>(device);
        inUse.kernels = kernels;
    }

    return kernels;
}

class DeviceEngine final : public ComputeCanvas::Engine
{
public:
    DeviceEngine(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
        , device(GPU::Device::shared())
        , pixelBytes(4 * std::max(width * height, 1))
        , queue(device)
        , clip(device.makeBuffer(pixelBytes))
        , pieces(device, queue, spareMemory)
        , rows(device, queue, spareMemory)
        , items(device, queue, spareMemory)
        , scratch(device)
        , state(device, queue, spareMemory, SubmissionQueue::mostInFlight)
        , coverage(device)
        , uploaded(device, queue, spareMemory)
        , gradientRecords(device, queue, spareMemory)
        , gradientRamps(device, queue, spareMemory)
        , hairline(device, queue, spareMemory)
        , sums(device.makeBuffer(4 * hairlineSumWords))
    {
        auto blank = Vector<std::uint32_t> {};
        blank.resize(std::max(width * height, 1), 0u);
        surfaces.add(device.makeBuffer(pixelBytes));
        surfaces[0].updateUnordered(blank.data(), pixelBytes);
        auto record = Vector<std::uint32_t> {};
        record.resize(gradientRecordWords, 0u);
        uploadGradients(record, gradientDitherWordsOf());
        auto table = Vector<std::uint32_t> {};
        table.resize(hairlineTableWords, 0u);
        hairline.write(table);
        sums.updateUnordered(table.data(), 4 * hairlineSumWords);
    }

    void upload(const Vector<std::int32_t>& piecesToUse,
                const Vector<std::uint32_t>& rowsToUse,
                std::int64_t scratchWords,
                int slots,
                std::int64_t coverageWords,
                const Vector<std::uint32_t>& uploadedToUse,
                const Vector<std::uint32_t>& hairlineToUse) override
    {
        pieces.write(piecesToUse);
        rows.write(rowsToUse);
        uploaded.write(uploadedToUse);
        hairline.write(hairlineToUse);
        scratch.reserve(device, 4 * std::max(scratchWords, std::int64_t {1}));
        coverage.reserve(device, 4 * std::max(coverageWords, std::int64_t {1}));

        if (slots > 0)
        {
            zeros.resize(std::max(zeros.size(), slots * coverageStateWords), 0);
            state.writeBytes(zeros.data(), 4 * slots * coverageStateWords);
        }
    }

    bool runsAhead() const override { return true; }
    bool readsTextures() const override { return true; }

    double submit(const Vector<std::uint32_t>& itemsToUse,
                  const Vector<PaintCall>& paints,
                  bool waits) override
    {
        items.write(itemsToUse);
        kernels->prepareFor(paints);

        auto started = Time::Instant::now();
        auto submission = makeOwned<SubmissionQueue::Submission>(device);
        fillNewClip(submission->commands);

        {
            auto pass = submission->commands.beginCompute("canvas");

            if (!itemsToUse.empty())
            {
                auto& kernel = kernels->coverage;
                kernel.pieces = pieces.get();
                kernel.rows = rows.get();
                kernel.items = items.get();
                kernel.state = state.get();
                kernel.scratch = scratch.buffer;
                kernel.coverage = coverage.buffer;
                pass.dispatch(kernel, itemsToUse.size() / 2);
            }

            for (const auto& paint: paints)
                dispatch(pass, paint);
        }

        queue.submit(std::move(submission));
        clipBeforeGrowth.reset();

        if (!waits)
            return 0;

        queue.noteWait();
        queue.finish();
        return secondsSince(started);
    }

    void finish() override { queue.finish(); }
    int blockingWaits() const override { return queue.waits(); }
    double gpuSeconds() const override { return queue.gpuSeconds(); }

    std::int64_t lastState() const override { return state.lastWrite(); }

    bool holdsState(std::int64_t upload) const override
    {
        return state.findWrite(upload) != nullptr;
    }

    Vector<std::int32_t> readState(std::int64_t upload, int slots) override
    {
        auto words = Vector<std::int32_t> {};
        words.resize(std::max(slots, 1) * coverageStateWords, 0);

        if (auto* held = state.findWrite(upload))
            held->read(words.data(), 4 * words.size());

        return words;
    }

    void uploadGradients(const Vector<std::uint32_t>& records,
                         const Vector<std::uint32_t>& ramps) override
    {
        if (records.empty())
            return;

        gradientRecords.write(records);
        gradientRamps.write(ramps);
    }

    void growSums(std::int64_t words) override
    {
        auto blank = Vector<std::uint32_t> {};
        blank.resize((int) std::max<std::int64_t>(words, hairlineSumWords), 0u);
        sums = device.makeBuffer(4 * blank.size());
        sums.updateUnordered(blank.data(), 4 * blank.size());
    }

    void growClip(std::int64_t words) override
    {
        if (!clipIsNew)
        {
            clipBeforeGrowth.emplace(std::move(clip));
            clipIsNew = true;
        }

        clip = device.makeBuffer(4 * words);
    }

    Vector<std::uint32_t> readClip(std::int64_t first, int count) override
    {
        auto words = Vector<std::uint32_t> {};
        words.resize(count, 0u);

        if (count > 0)
        {
            submitNewClip();
            queue.noteWait();
            clip.read(words.data(), 4 * (std::int64_t) count, 4 * first);
        }

        return words;
    }

    void writeClip(std::int64_t first, const Vector<std::uint32_t>& words) override
    {
        if (words.empty())
            return;

        submitNewClip();

        // Buffer::update waits on some backends.
        if (queue.completed() < queue.submitted())
            queue.noteWait();

        clip.update(words.data(), 4 * words.size(), 4 * first);
    }

    void addSurface(std::int64_t words) override
    {
        surfaces.add(device.makeBuffer(4 * words));
    }

    Vector<std::uint32_t> readTarget() override { return read(surfaces[0]); }

    const GPU::Buffer& targetBuffer() override { return surfaces[0]; }

private:
    // The words before the growth, then zeros.
    void fillNewClip(GPU::CommandBuffer& commands)
    {
        if (!clipIsNew)
            return;

        auto kept = std::int64_t {0};

        if (clipBeforeGrowth)
        {
            kept = clipBeforeGrowth->size();
            commands.copy(*clipBeforeGrowth, clip, 0, 0, kept);
        }

        commands.fill({&clip, kept, clip.size() - kept});
        clipIsNew = false;
    }

    void submitNewClip()
    {
        if (!clipIsNew)
            return;

        auto submission = makeOwned<SubmissionQueue::Submission>(device);
        fillNewClip(submission->commands);
        queue.submit(std::move(submission));
        clipBeforeGrowth.reset();
    }

    void dispatch(GPU::ComputePass& pass, const PaintCall& paint)
    {
        switch (paint.kind)
        {
            case PaintKind::gradient:
                if (isAdvancedGradient(paint))
                    dispatchGradient(pass, *kernels->advancedGradient, paint);
                else
                    dispatchGradient(pass, kernels->gradient, paint);
                break;
            case PaintKind::hairline:
                dispatchHairline(pass, paint);
                break;
            case PaintKind::clear:
                dispatchClear(pass, surfaces[paint.target.surface], paint);
                break;
            case PaintKind::clearCoverage:
                dispatchClear(pass, coverage.buffer, paint);
                break;
            case PaintKind::maskCopy:
                dispatchMaskCopy(pass, paint);
                break;
            case PaintKind::textureSample:
                dispatchSample(pass, *kernels->textureSample, paint);
                break;
            case PaintKind::premultipliedSample:
                dispatchSample(pass, *kernels->premultipliedSample, paint);
                break;
            case PaintKind::transformedTextureSample:
                dispatchSample(pass, *kernels->transformedTextureSample, paint);
                break;
            case PaintKind::transformedPremultipliedSample:
                dispatchSample(
                    pass, *kernels->transformedPremultipliedSample, paint);
                break;
            case PaintKind::landing:
                if (isAdvancedLanding(paint))
                    dispatchLanding(pass, *kernels->advancedLanding, paint);
                else
                    dispatchLanding(pass, *kernels->landing, paint);
                break;
            case PaintKind::image:
                if (isAdvancedImage(paint))
                    dispatchImage(pass, *kernels->advancedImage, paint);
                else
                    dispatchImage(pass, *kernels->image, paint);
                break;
            case PaintKind::transformedImage:
                if (isAdvancedTransformedImage(paint))
                    dispatchImage(pass, *kernels->advancedTransformedImage, paint);
                else
                    dispatchImage(pass, *kernels->transformedImage, paint);
                break;
            case PaintKind::rowBlur:
                kernels->rowBlur->source = blurSourceOf(paint);
                dispatchBlur(pass, *kernels->rowBlur, paint);
                break;
            case PaintKind::columnBlur:
                dispatchBlur(pass, *kernels->columnBlur, paint);
                break;
            case PaintKind::firstReduction:
                dispatchReduction(pass, *kernels->firstReduction, paint);
                break;
            case PaintKind::secondReduction:
                dispatchReduction(pass, *kernels->secondReduction, paint);
                break;
            case PaintKind::coverage:
                if (isAdvancedPaint(paint))
                    dispatchPaint(pass, *kernels->advancedPaint, paint);
                else
                    dispatchPaint(pass, kernels->paint, paint);
                break;
        }
    }

    void dispatchHairline(GPU::ComputePass& pass, const PaintCall& paint)
    {
        auto& kernel = kernels->hairline;
        kernel.hairline = hairline.get();
        kernel.sums = sums;

        auto dispatchPart = [&](std::int64_t first, int threads)
        {
            setHairline(kernel, paint, first);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatchPart);
    }

    const GPU::Buffer& blurSourceOf(const PaintCall& paint) const
    {
        switch (paint.blurSource)
        {
            case BlurSource::clip:
                return clip;
            case BlurSource::uploaded:
                return uploaded.get();
            case BlurSource::layer:
                break;
        }

        return surfaces[paint.layer.surface];
    }

    template <typename Kernel>
    void dispatchBlur(GPU::ComputePass& pass, Kernel& kernel, const PaintCall& paint)
    {
        kernel.weights = uploaded.get();
        kernel.coverage = coverage.buffer;

        auto dispatchPart = [&](std::int64_t first, int threads)
        {
            kernel.setPass(paint.blur, first, paint.first + paint.count);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatchPart);
    }

    template <typename Kernel>
    void dispatchReduction(GPU::ComputePass& pass,
                           Kernel& kernel,
                           const PaintCall& paint)
    {
        kernel.uploaded = uploaded.get();
        kernel.reduced = coverage.buffer;

        auto dispatchPart = [&](std::int64_t first, int threads)
        {
            kernel.setPass(paint.reduction, first, paint.first + paint.count);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatchPart);
    }

    void dispatchClear(GPU::ComputePass& pass,
                       const GPU::Buffer& words,
                       const PaintCall& paint)
    {
        auto& kernel = *kernels->clear;
        kernel.target = words;

        auto dispatchPart = [&](std::int64_t first, int threads)
        {
            setClear(kernel, paint, first);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatchPart);
    }

    void dispatchMaskCopy(GPU::ComputePass& pass, const PaintCall& paint)
    {
        auto& kernel = *kernels->maskCopy;
        kernel.masks = *paint.texture;
        kernel.texelBits = paint.texture->format() == GPU::TextureFormat::R8Unorm
                               ? MaskCopyKernel::redAlone
                               : MaskCopyKernel::everyChannel;
        dispatchPieces(pass, kernel, paint);
    }

    template <typename Kernel>
    void dispatchSample(GPU::ComputePass& pass,
                        Kernel& kernel,
                        const PaintCall& paint)
    {
        kernel.image = *paint.texture;
        kernel.setSampling(paint.sampling);
        dispatchPieces(pass, kernel, paint);
    }

    template <typename Kernel>
    void dispatchPieces(GPU::ComputePass& pass,
                        Kernel& kernel,
                        const PaintCall& paint)
    {
        kernel.records = uploaded.get();
        kernel.coverage = coverage.buffer;
        kernel.texelCount = (unsigned) (paint.first + paint.count);
        kernel.recordBase = paint.base;
        kernel.recordCount = paint.records;

        auto dispatchPart = [&](std::int64_t first, int threads)
        {
            kernel.firstTexel = (unsigned) first;
            pass.dispatch(kernel, threads);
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
            setLanding(kernel, paint, first);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatchPart);
    }

    template <typename Kernel>
    void
        dispatchImage(GPU::ComputePass& pass, Kernel& kernel, const PaintCall& paint)
    {
        kernel.image = uploaded.get();
        kernel.samples = paint.uploaded ? uploaded.get() : coverage.buffer;
        kernel.clip = clip;
        kernel.target = surfaces[paint.target.surface];

        auto dispatchPart = [&](std::int64_t first, int threads)
        {
            setImage(kernel, paint, first);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatchPart);
    }

    template <typename Kernel>
    void
        dispatchPaint(GPU::ComputePass& pass, Kernel& kernel, const PaintCall& paint)
    {
        kernel.coverage = paint.uploaded ? uploaded.get() : coverage.buffer;
        kernel.clip = clip;
        kernel.target = surfaces[paint.target.surface];
        kernel.sums = sums;
        kernel.hairline = hairline.get();

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setPaint(kernel, paint, first);
            pass.dispatch(kernel, threads);
        };
        inDispatches(paint, dispatch);
    }

    template <typename Kernel>
    void dispatchGradient(GPU::ComputePass& pass,
                          Kernel& kernel,
                          const PaintCall& paint)
    {
        kernel.records = gradientRecords.get();
        kernel.ramps = gradientRamps.get();
        kernel.clip = clip;
        kernel.target = surfaces[paint.target.surface];

        auto dispatch = [&](std::int64_t first, int threads)
        {
            setGradient(kernel, paint, first);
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

    int width;
    int height;
    GPU::Device& device;
    std::int64_t pixelBytes;
    SubmissionQueue queue;
    SpareMemory spareMemory;
    GPU::Buffer clip;
    std::optional<GPU::Buffer> clipBeforeGrowth;
    bool clipIsNew = true;
    Vector<GPU::Buffer> surfaces;
    RotatingBuffer pieces;
    RotatingBuffer rows;
    RotatingBuffer items;
    GrowingBuffer scratch;
    RotatingBuffer state;
    GrowingBuffer coverage;
    RotatingBuffer uploaded;
    RotatingBuffer gradientRecords;
    RotatingBuffer gradientRamps;
    RotatingBuffer hairline;
    GPU::Buffer sums;
    Vector<std::int32_t> zeros;
    std::shared_ptr<DeviceKernels> kernels = DeviceKernels::of(device);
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

std::int64_t pixelCountOf(const PixelBox& box)
{
    return (std::int64_t) (box.right - box.left) * (box.bottom - box.top);
}

bool holds(const PixelBox& outer, const PixelBox& inner)
{
    return intersectBoxes(outer, inner) == inner;
}

// The least box around both; an all-zero box adds nothing.
PixelBox boxAround(const PixelBox& a, const PixelBox& b)
{
    if (a == PixelBox {})
        return b;

    if (b == PixelBox {})
        return a;

    return {std::min(a.left, b.left),
            std::min(a.top, b.top),
            std::max(a.right, b.right),
            std::max(a.bottom, b.bottom)};
}

// A caster or a layer grown by its shadow's reach.
void requireWithinWidth(const PixelBox& box)
{
    if (box.right - box.left > ComputeCanvas::largestWidth
        || box.bottom - box.top > ComputeCanvas::largestWidth)
        throw std::length_error("eacp-canvas-gpu: a shadow reaches over more than "
                                "ComputeCanvas::largestWidth pixels");
}

bool isWholePixels(const SubpixelBox& box)
{
    return box.left % subpixelScale == 0 && box.bottom % subpixelScale == 0
           && box.right % subpixelScale == 0 && box.top % subpixelScale == 0;
}

SubpixelBox boxWithin(const SubpixelBox& box, const BitmapPlace& place)
{
    auto left = place.box.left * subpixelScale;
    auto bottom = (place.canvasHeight - place.box.bottom) * subpixelScale;
    return {
        box.left - left, box.bottom - bottom, box.right - left, box.top - bottom};
}

// The rect from the frame's corner, its sides quantized from the canvas's.
Rect rectWithin(const Rect& rect, const BitmapPlace& place)
{
    if (place.isWholeCanvas())
        return rect;

    auto r = quantizedFillRect(rect);
    return {r.x - place.box.left,
            r.y - (place.canvasHeight - place.box.bottom),
            r.width,
            r.height};
}

// A box fill's coverage of the frame, inside a clip of rects alone where there is
// one. The rule for a shape with a shadow needs every pixel of the frame.
RectCoverage boxCoverage(const SubpixelBox& box,
                         const std::optional<Rect>& clip,
                         const BitmapPlace& frame,
                         const std::optional<PixelBox>& shadowedClip)
{
    auto within = boxWithin(box, frame);

    if (!clip)
        return coverageOfBox(within, frame.width(), frame.height());

    auto clipWithin = rectWithin(*clip, frame);

    if (shadowedClip && !isWholePixels(box))
        return coverageOfBox(within,
                             clipWithin,
                             frame.width(),
                             frame.height(),
                             frame.toBitmap(*shadowedClip));

    return coverageOfBox(within, clipWithin, frame.width(), frame.height());
}

// Columns or rows of [from, to) a side falls in, one more on each side.
int pixelAround(double side, int from, int to)
{
    return (int) std::min(std::max((double) from, side), (double) to);
}

// rasterizeFillRect's coverage of the frame.
RectCoverage rectCoverage(const Rect& rect, const BitmapPlace& frame)
{
    constexpr auto margin = 2.0;
    const auto& box = frame.box;
    auto r = quantizedFillRect(rect);
    auto top = frame.canvasHeight - (r.y + r.height);
    auto around = PixelBox {
        pixelAround(std::floor(r.x) - margin, box.left, box.right),
        pixelAround(std::floor(top) - margin, box.top, box.bottom),
        pixelAround(std::ceil(r.x + r.width) + margin, box.left, box.right),
        pixelAround(std::ceil(top + r.height) + margin, box.top, box.bottom)};

    if (around.left >= around.right || around.top >= around.bottom)
        return {};

    auto coverage = coverageOfFillRect(rect, around, frame.canvasHeight);
    coverage.left = around.left - box.left;
    coverage.top = around.top - box.top;
    return coverage;
}

RectCoverage rectCoverage(const Rect& rect,
                          const std::optional<Rect>& clip,
                          const BitmapPlace& frame,
                          const std::optional<PixelBox>& shadowedClip)
{
    if (!clip)
        return rectCoverage(rect, frame);

    auto within = rectWithin(rect, frame);
    auto clipWithin = rectWithin(*clip, frame);

    if (shadowedClip)
        return coverageOfFillRect(within,
                                  clipWithin,
                                  frame.width(),
                                  frame.height(),
                                  frame.toBitmap(*shadowedClip));

    return coverageOfFillRect(within, clipWithin, frame.width(), frame.height());
}

bool isBlankAcross(const LineCoverage& line, std::span<const LineCoverage> crossing)
{
    auto isBlank = [&](const LineCoverage& other)
    { return crossedCoverage(line, other) == 0; };

    return (line.plain == 0 && line.widened == 0)
           || std::all_of(crossing.begin(), crossing.end(), isBlank);
}

// `lines` without those at its ends that are blank all across `crossing`.
std::span<const LineCoverage> trimmed(std::span<const LineCoverage> lines,
                                      std::span<const LineCoverage> crossing)
{
    while (!lines.empty() && isBlankAcross(lines.front(), crossing))
        lines = lines.subspan(1);

    while (!lines.empty() && isBlankAcross(lines.back(), crossing))
        lines = lines.first(lines.size() - 1);

    return lines;
}

Path moved(const Path& path, const ShadowShift& shift)
{
    if (shift.right == 0 && shift.up == 0)
        return path;

    return transformed(
        path, {1.0, 0.0, 0.0, 1.0, (double) shift.right, (double) shift.up});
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
// the edge pieces for the kernel or a rectangle's lineWords.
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

    // coveragePairs' indices, row after row of the band.
    Vector<std::int32_t> byLeft;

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

            const auto& starts = fill.edges->rowStarts;
            auto byLeftAt = starts[row] - starts[fill.firstRow];

            for (auto i = 0; i < rowPieces.size(); ++i)
                pieces.add(fill.byLeft[byLeftAt + i]);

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
    auto& slot = slots.create();
    slot.capacity = pixels;
    slot.frame = canvasBox();
    clipWords = pixels;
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
    paint.count = pixelCountOf(box);
}

void recordSubmission(CoverageStatistics& stats,
                      const CoverageLimits& limits,
                      std::int64_t bound)
{
    require(bound <= limits.submissionFuel,
            "eacp-canvas-gpu: submission bound exceeded");
    ++stats.submissions;
    stats.largestSubmissionBound = std::max(stats.largestSubmissionBound, bound);
}

// `seconds`: zero for a submission that was not waited for.
void recordWork(CoverageStatistics& stats, double seconds, std::int64_t used)
{
    stats.coverageSeconds += seconds;
    stats.largestSubmissionUsed = std::max(stats.largestSubmissionUsed, used);

    if (seconds > stats.longestSubmission)
    {
        stats.longestSubmission = seconds;
        stats.longestSubmissionUsed = used;
    }
}

Vector<std::int32_t> readState(ComputeCanvas::Engine& engine,
                               CoverageStatistics& stats,
                               const GrantedRows& granted)
{
    auto started = Time::Instant::now();
    auto state = engine.readState(granted.state, granted.bounds.size());
    stats.readbackSeconds += secondsSince(started);
    ++stats.stateReadbacks;
    return state;
}

bool isFinished(const Vector<std::int32_t>& state, int slot)
{
    return state[slot * coverageStateWords + coveragePhaseWord] == coverageDone;
}

std::int64_t fuelSpentBy(const Vector<std::int32_t>& state, int slot)
{
    return state[slot * coverageStateWords + coverageUsedWord];
}

// Checks what the submission's rows spent against their grants and bounds; returns
// what the submission spent.
std::int64_t checkedFuel(CoverageStatistics& stats,
                         const GrantedRows& granted,
                         const Vector<std::int32_t>& state)
{
    auto total = granted.paintPixels;

    for (auto k = 0; k < granted.items.size() / 2; ++k)
    {
        auto slot = (int) granted.items[2 * k];
        auto grant = granted.grantOf(k);
        auto used = fuelSpentBy(state, slot);
        auto phase = state[slot * coverageStateWords + coveragePhaseWord];

        require(phase != coverageOverflow,
                "eacp-canvas-gpu: a row found more crossings than its bound");
        require(used >= 0 && used < grant + CoverageCost::maxStep,
                "eacp-canvas-gpu: a thread overran its fuel");
        require(isFinished(state, slot) || (double) grant < granted.bounds[slot],
                "eacp-canvas-gpu: a row exceeded its work bound");

        total += used;
        stats.largestGrant = std::max(stats.largestGrant, grant);
        stats.largestThreadUsed = std::max(stats.largestThreadUsed, used);
    }

    return total;
}

void checkLater(ComputeCanvas::Engine& engine,
                CoverageStatistics& stats,
                GrantedRows granted)
{
    auto& unchecked = engine.unchecked;

    while (!unchecked.empty() && !engine.holdsState(unchecked.front().state))
    {
        unchecked.removeAt(0);
        ++stats.uncheckedSubmissions;
    }

    unchecked.add(std::move(granted));
}

// Waits for the GPU, then checks the rows of the submissions left running.
void settle(ComputeCanvas::Engine& engine, CoverageStatistics& stats)
{
    engine.finish();

    for (const auto& granted: std::exchange(engine.unchecked, {}))
    {
        if (!engine.holdsState(granted.state))
        {
            ++stats.uncheckedSubmissions;
            continue;
        }

        auto state = readState(engine, stats, granted);
        recordWork(stats, 0, checkedFuel(stats, granted, state));
    }
}

// Paints of at most submissionFuel pixels in all, in one submission.
void paintAll(ComputeCanvas::Engine& engine,
              CoverageStatistics& stats,
              const CoverageLimits& limits,
              const Vector<PaintCall>& paints,
              std::int64_t pixels)
{
    recordSubmission(stats, limits, pixels);
    recordWork(stats, engine.submit({}, paints, false), pixels);
}

// Runs the uploaded rows to the end. Each submission grants every unfinished
// row its remaining work bound, at most threadFuel; when those exceed the
// submission's fuel, at most an equal share of it, and holds only as many rows
// as the submission's bound allows. A submission whose grants cover every unfinished
// row's whole bound is the last, and is left running where the engine runs ahead. After
// any other the kernel's own count of what each row spent comes back and is checked
// against its grant and the work bound. The paints join the first submission when its
// grants cover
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
        auto wholeOf = [&](int slot)
        { return (std::int64_t) std::max(1.0, std::ceil(remaining[slot])); };

        auto fullGrants = std::int64_t {0};

        for (auto slot = 0; slot < slots; ++slot)
            if (!done[slot])
                fullGrants += std::min(limits.threadFuel, wholeOf(slot)) + maxStep;

        auto equalShare = std::clamp(limits.submissionFuel / unfinished - maxStep,
                                     std::int64_t {1},
                                     limits.threadFuel);
        auto share =
            fullGrants <= limits.submissionFuel ? limits.threadFuel : equalShare;
        auto granted = GrantedRows {};
        granted.bounds = remaining;
        granted.state = engine.lastState();
        auto bound = std::int64_t {0};
        auto coversAll = true;

        for (auto slot = 0; slot < slots; ++slot)
        {
            if (done[slot])
                continue;

            auto whole = wholeOf(slot);
            auto grant = std::min(share, whole);

            if (bound + grant + maxStep > limits.submissionFuel)
            {
                coversAll = false;
                break;
            }

            coversAll = coversAll && grant >= whole;
            granted.items.add((std::uint32_t) slot);
            granted.items.add((std::uint32_t) grant);
            bound += grant + maxStep;
        }

        require(!granted.items.empty(),
                "eacp-canvas-gpu: a submission holds no row");

        auto withPaints = first && !paints.empty() && coversAll
                          && bound + paintPixels <= limits.submissionFuel;
        granted.paintPixels = withPaints ? paintPixels : 0;
        painted = painted || withPaints;
        first = false;

        auto isLeftRunning = coversAll && engine.runsAhead();
        recordSubmission(stats, limits, bound + granted.paintPixels);
        auto seconds = engine.submit(granted.items,
                                     withPaints ? paints : Vector<PaintCall> {},
                                     !isLeftRunning);

        if (isLeftRunning)
        {
            checkLater(engine, stats, std::move(granted));
            break;
        }

        auto state = readState(engine, stats, granted);
        recordWork(stats, seconds, checkedFuel(stats, granted, state));

        for (auto k = 0; k < granted.items.size() / 2; ++k)
        {
            auto slot = (int) granted.items[2 * k];
            remaining[slot] -= (double) fuelSpentBy(state, slot);

            if (isFinished(state, slot))
            {
                done[slot] = true;
                --unfinished;
            }
        }
    }

    return painted;
}
} // namespace

const CoverageStatistics& ComputeCanvas::statistics() const
{
    flush();
    settle(*engine, stats);
    stats.gpuSeconds = engine->gpuSeconds();
    stats.blockingWaits = engine->blockingWaits();
    return stats;
}

void ComputeCanvas::coverEdges(const EdgePieces& edges,
                               FillRule rule,
                               const Paint& how,
                               const PixelBox& box,
                               int fromRow,
                               int toRow)
{
    auto planned = Time::Instant::now();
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
        auto pairs = coveragePairs(rowPieces, fill.byLeft);
        auto words =
            coverageScratchWords(rowPieces.size(), pairs.crossings, fill.columns);

        if (words > limits.scratchWords)
            throw std::length_error("eacp-canvas-gpu: a row's coverage scratch "
                                    "exceeds CoverageLimits::scratchWords");

        fill.crossings.add(pairs.crossings);
        fill.scratchWords.add(words);
        fill.bounds.add(coverageWorkBound(
            rowPieces.size(), pairs, coverageSlabs(rowPieces), fill.columns));
    }

    stats.planSeconds += secondsSince(planned);
    enqueue(fill);
}

// Uploads the columns and rows of the coverage's nonzero box.
void ComputeCanvas::coverRect(const RectCoverage& coverage,
                              const Paint& how,
                              const PixelBox& box,
                              int fromRow,
                              int toRow)
{
    auto boxHeight = (std::int64_t) box.bottom - box.top;
    auto fill = Fill {};
    fill.how = how;
    fill.box = box;

    auto rowCount = (std::int64_t) coverage.rows.size();
    auto firstY =
        std::clamp(boxHeight - toRow - coverage.top, std::int64_t {0}, rowCount);
    auto endY = std::clamp(boxHeight - fromRow - coverage.top, firstY, rowCount);

    auto rows =
        trimmed(constSpanOf(coverage.rows)
                    .subspan((std::size_t) firstY, (std::size_t) (endY - firstY)),
                constSpanOf(coverage.columns));
    auto columns = trimmed(constSpanOf(coverage.columns), rows);

    if (!rows.empty())
    {
        auto top = coverage.top + (int) (rows.data() - coverage.rows.data());
        fill.lastRow = (int) boxHeight - 1 - top;
        fill.firstRow = fill.lastRow - (int) rows.size() + 1;
        fill.firstColumn =
            coverage.left + (int) (columns.data() - coverage.columns.data());
        fill.columns = (int) columns.size();
        fill.uploaded.reserve((int) (columns.size() + rows.size()));

        for (auto lines: {columns, rows})
            for (const auto& line: lines)
                fill.uploaded.add(PaintKernel::lineWord(line));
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

    auto uploadStarted = Time::Instant::now();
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
PaintCall ComputeCanvas::fillPaintOf(const Fill& fill)
{
    auto paint = coverageCallOf(fill);
    auto window = PixelBox {paint.windowLeft,
                            paint.windowTop,
                            paint.windowLeft + paint.windowWidth,
                            paint.windowTop + paint.windowRows};
    auto shown = intersectBoxes(window, targetBox());
    inkTarget(shown);
    paint.target = targetPixels();
    paintBox(paint, shown);
    return paint;
}

// A clip's paint: its window, and the pixels its slot held other than zero
// before, which it clears; the slot then holds zero outside the window.
PaintCall ComputeCanvas::clipPaintOf(const Fill& fill)
{
    auto paint = coverageCallOf(fill);
    auto& slot = slots[clipSlot];
    auto window = PixelBox {};

    if (!fill.isEmpty())
        window = intersectBoxes({paint.windowLeft,
                                 paint.windowTop,
                                 paint.windowLeft + paint.windowWidth,
                                 paint.windowTop + paint.windowRows},
                                slot.frame);

    paintBox(paint, boxAround(window, slot.support));
    slot.support = window;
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

            auto uploadStarted = Time::Instant::now();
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
        auto uploadStarted = Time::Instant::now();
        engine->upload({}, {}, 0, 0, 0, fill.uploaded, {});
        stats.uploadSeconds += secondsSince(uploadStarted);
    }

    paintInParts(paint);
}

// One paint in submissions of at most submissionFuel, a pixel taking `pixelCost`.
void ComputeCanvas::paintInParts(const PaintCall& paint, std::int64_t pixelCost)
{
    auto perSubmission = limits.submissionFuel / pixelCost;

    for (auto first = std::int64_t {0}; first < paint.count; first += perSubmission)
    {
        auto part = paint;
        part.first = first;
        part.count = std::min(perSubmission, paint.count - first);
        auto parts = Vector<PaintCall> {};
        parts.add(part);
        paintAll(*engine, stats, limits, parts, part.count * pixelCost);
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

PixelBox ComputeCanvas::targetFrame() const
{
    return layers.empty() ? canvasBox() : layers.back().frame;
}

BitmapPlace ComputeCanvas::getPlace() const
{
    return {targetBox(), targetFrame(), width, height};
}

std::optional<PixelBox> ComputeCanvas::clipPixelBox() const
{
    return clipExtent.getPixelBox(targetBox(), height);
}

ComputeCanvas::TargetPixels ComputeCanvas::targetPixels() const
{
    return layers.empty() ? TargetPixels {.width = (std::uint32_t) width}
                          : pixelsOf(layers.back());
}

ComputeCanvas::TargetPixels ComputeCanvas::pixelsOf(const Layer& layer)
{
    const auto& stored = layer.stored;
    auto storedWidth = (std::uint32_t) (stored.right - stored.left);
    auto corner =
        (std::uint32_t) stored.top * storedWidth + (std::uint32_t) stored.left;
    return {layer.surface, 0u - corner, storedWidth};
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

void ComputeCanvas::pushLayer(const Layer& layer)
{
    save();
    release(clipSlot);
    hasClip = false;
    clipSlot = -1;
    clipRect.reset();
    clipExtent = {};
    clipSteps.reset();
    layers.add(layer);
}

void ComputeCanvas::openLayer(const PixelBox& box)
{
    requireWithinWidth(box);
    ++stats.layers;
    auto layer = Layer {};
    layer.box = box;
    layer.frame = boxAround(targetFrame(), box);
    pushLayer(layer);

    if (pixelCountOf(box) > 0)
        storeLayer(layers.back(), box);
}

void ComputeCanvas::storeLayer(Layer& layer, const PixelBox& pixels)
{
    layer.stored = pixels;
    layer.surface = takeSurface(pixelCountOf(pixels));

    auto clear = PaintCall {};
    clear.kind = PaintKind::clear;
    clear.target = pixelsOf(layer);
    clear.count = pixelCountOf(pixels);
    enqueuePixels(clear);
}

void ComputeCanvas::inkTarget(const PixelBox& box)
{
    if (layers.empty() || box == PixelBox {})
        return;

    auto& layer = layers.back();

    if (layer.surface == 0)
        storeLayer(layer, box);

    layer.ink = boxAround(layer.ink, box);
}

void ComputeCanvas::drawWithShadow(const DrawShape& draw,
                                   const Shadow& shadow,
                                   const Paint& ink,
                                   const std::optional<Paint>& shadowInk)
{
    auto clipBox = clipPixelBox();

    if (!clipBox || targetBox() == PixelBox {})
        return;

    auto weights = shadowWeights(shadowRadius(shadow.blur));
    auto shapeBox = shadowedShapeBox(*clipBox, shadow);
    auto isShared = pixelCountOf(shapeBox) <= largestPixels;
    auto casterBox =
        isShared ? shapeBox : shadowCasterBox(*clipBox, shadow, weights);
    requireWithinWidth(casterBox);
    ++stats.shadows;

    auto caster = Layer {};
    caster.box = casterBox;
    caster.frame = casterBox;
    pushLayer(caster);
    auto white = Paint {.mode = PaintKernel::colorMode,
                        .color = 0xffffffffu,
                        .blend = blendNumber(BlendMode::normal)};
    draw(white, std::nullopt, {});
    caster = layers.back();
    layers.erase(layers.end() - 1, layers.end());
    restore();

    if (shadowInk)
    {
        auto shift = shadowShiftOf(shadow);
        auto isSharpBox = caster.holdsBox && weights.size() == 1;
        auto clipIsPartial = clipRect && !hasWholeSides(*clipRect);

        if (isSharpBox && clipIsPartial)
            draw(*shadowInk, clipBox, shift);
        else
            castShadow(caster, shift, weights, *clipBox, *shadowInk, isSharpBox);
    }

    if (isShared && !caster.holdsBox && !caster.holdsMasks)
        castShadow(caster, {}, shadowWeights(0), targetBox(), ink, false);
    else
        draw(ink, clipBox, {});

    if (caster.surface > 0)
        surfaces[caster.surface].isFree = true;
}

// A caster's coverage, blurred, painted by `how` through the clip.
void ComputeCanvas::castShadow(const Layer& caster,
                               const ShadowShift& shift,
                               const Vector<int>& weights,
                               const PixelBox& landing,
                               Paint how,
                               bool coverageIsBox)
{
    if (caster.ink == PixelBox {})
        return;

    constexpr auto alphaShift = 24u;
    auto pixels = pixelsOf(caster);
    auto blur = PaintCall {};
    blur.layer = pixels;
    castPixels({pixels.base, pixels.width, alphaShift, caster.ink},
               blur,
               shift,
               weights,
               landing,
               how,
               coverageIsBox,
               {});
}

void ComputeCanvas::castPixels(const CasterPixels& caster,
                               const PaintCall& blur,
                               const ShadowShift& shift,
                               const Vector<int>& weights,
                               const PixelBox& landing,
                               Paint how,
                               bool coverageIsBox,
                               const Vector<std::uint32_t>& casterWords)
{
    readClip(how, coverageIsBox);
    auto landed =
        hasClip ? intersectBoxes(landing, slots[clipSlot].support) : landing;
    auto paint = PaintCall {};
    paint.how = how;
    paint.target = targetPixels();
    enqueueCast(caster, blur, shift, weights, landed, paint, casterWords);
}

void ComputeCanvas::castMask(const Mask& caster,
                             const PixelBox& casterBox,
                             const Shadow& shadow,
                             const Paint& shadowInk)
{
    auto clipBox = clipPixelBox();

    if (!clipBox)
        return;

    ++stats.shadows;
    auto weights = shadowWeights(shadowRadius(shadow.blur));
    auto box = intersectBoxes(casterBox, shadowCasterBox(*clipBox, shadow, weights));

    if (box == PixelBox {})
        return;

    auto words = Vector<std::uint32_t> {};
    words.reserve((int) pixelCountOf(box));

    for (auto y = box.top; y < box.bottom; ++y)
        for (auto x = box.left; x < box.right; ++x)
            words.add(caster.at(x - casterBox.left, y - casterBox.top));

    auto boxWidth = (std::uint32_t) (box.right - box.left);
    auto corner = (std::uint32_t) box.top * boxWidth + (std::uint32_t) box.left;
    auto blur = PaintCall {};
    blur.blurSource = BlurSource::uploaded;
    castPixels({.base = 0u - corner, .width = boxWidth, .ink = box},
               blur,
               shadowShiftOf(shadow),
               weights,
               *clipBox,
               shadowInk,
               false,
               words);
}

// The caster blurred into coverage words of its own, and the paint of them. The base
// of a caster read from `casterWords` counts from their first.
void ComputeCanvas::enqueueCast(const CasterPixels& caster,
                                PaintCall blur,
                                const ShadowShift& shift,
                                const Vector<int>& weights,
                                const PixelBox& landing,
                                PaintCall paint,
                                const Vector<std::uint32_t>& casterWords)
{
    auto plan = planShadow(caster, shift, weights, landing);

    if (!plan)
        return;

    if (paint.how.paints())
        inkTarget(plan->lit);

    auto calls = Vector<PaintCall> {};
    auto fuel = plan->rows.count * plan->rows.threadCost(limits);
    blur.kind = PaintKind::rowBlur;
    blur.blur = plan->rows;
    blur.count = plan->rows.count;
    calls.add(blur);

    if (plan->columns)
    {
        fuel += plan->columns->count * plan->columns->threadCost(limits);
        blur.kind = PaintKind::columnBlur;
        blur.blur = *plan->columns;
        blur.count = plan->columns->count;
        calls.add(blur);
    }

    paint.base = plan->coverageBase;
    paint.windowLeft = plan->lit.left;
    paint.windowTop = plan->lit.top;
    paint.windowWidth = plan->lit.right - plan->lit.left;
    paint.windowRows = plan->lit.bottom - plan->lit.top;
    paintBox(paint, plan->lit);
    fuel += paint.count;

    auto& b = *batch;
    auto uploadedWords = (std::int64_t) weights.size() + casterWords.size();

    auto uploadTo = [&](Vector<std::uint32_t>& words)
    {
        for (auto weight: weights)
            words.add((std::uint32_t) weight);

        if (blur.blurSource == BlurSource::uploaded)
            calls[0].blur.sourceBase += (std::uint32_t) words.size();

        for (auto word: casterWords)
            words.add(word);
    };

    if (fuel > limits.submissionFuel || uploadedWords > batchImageWords)
    {
        flush();
        auto uploadStarted = Time::Instant::now();
        auto words = Vector<std::uint32_t> {};
        uploadTo(words);
        engine->upload({}, {}, 0, 0, plan->coverageWords, words, {});
        stats.uploadSeconds += secondsSince(uploadStarted);

        for (const auto& call: calls)
            paintInParts(call, call.blur.threadCost(limits));

        paintInParts(paint);
        return;
    }

    if (b.paints.size() + calls.size() >= batchPaints
        || b.paintPixels + fuel > limits.submissionFuel
        || b.uploaded.size() + uploadedWords > batchImageWords)
        flush();

    auto coverageAt = (std::uint32_t) b.coverageWords;
    auto weightsAt = (std::uint32_t) b.uploaded.size();
    uploadTo(b.uploaded);

    for (auto& call: calls)
    {
        call.blur.moveCoverage(coverageAt);
        call.blur.weightBase = weightsAt;
        b.paints.add(call);
    }

    paint.base += coverageAt;
    b.paints.add(paint);
    b.coverageWords += plan->coverageWords;
    b.paintPixels += fuel;
}

void ComputeCanvas::landLayer(double globalAlpha,
                              BlendMode mode,
                              const Shadow& shadow,
                              const std::optional<Paint>& shadowInk)
{
    auto layer = layers.back();
    layers.erase(layers.end() - 1, layers.end());
    auto clipBox = clipPixelBox();

    if (shadowInk && clipBox)
    {
        ++stats.shadows;
        castShadow(layer,
                   shadowShiftOf(shadow),
                   shadowWeights(shadowRadius(shadow.blur)),
                   *clipBox,
                   *shadowInk,
                   false);
    }

    if (layer.surface > 0)
        surfaces[layer.surface].isFree = true;

    auto box = intersectBoxes(layer.box, targetBox());
    coverTargetWithClip();

    if (hasClip)
        box = intersectBoxes(box, slots[clipSlot].support);

    if (box == PixelBox {})
        return;

    inkTarget(box);

    auto landing = PaintCall {};
    landing.kind = PaintKind::landing;
    landing.target = targetPixels();
    landing.layer = pixelsOf(layer);
    blendThroughClip(
        landing, globalAlpha, mode, intersectBoxes(layer.box, targetBox()), true);
    paintBox(landing, box);
    enqueuePixels(landing);
}

void ComputeCanvas::blendThroughClip(PaintCall& call,
                                     double globalAlpha,
                                     BlendMode mode,
                                     const PixelBox& box,
                                     bool landsAsLayer)
{
    auto isFaded = (float) globalAlpha < 1.0f;
    auto dependsOnEdges =
        landsAsLayer && mode == BlendMode::destinationAtop && !isFaded;
    auto edges = dependsOnEdges ? clipEdgesWithin(box) : ClipEdges::hard;
    call.landingAlpha = premultiply(1.0, 1.0, 1.0, globalAlpha).a;
    call.byLayerRule = landsAsLayer && landsByLayerRule(mode, isFaded, edges);
    call.how.blend = blendNumber(mode);
    readClip(call.how, false);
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
        region.intersect(
            steps[i]->path,
            steps[i]->rule,
            BitmapPlace {steps[i]->box, steps[i]->frame, width, height});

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

void ComputeCanvas::readClip(Paint& how, bool coverageIsBox)
{
    coverTargetWithClip();
    how.clipBase = baseOf(clipSlot);
    how.clipWidth = widthOf(clipSlot);
    how.clipRule = clipRuleFor(coverageIsBox);
}

void ComputeCanvas::drawPath(const Path& path,
                             FillRule rule,
                             Paint how,
                             const std::optional<PixelBox>& shadowedClip,
                             const ShadowShift& shift)
{
    auto started = Time::Instant::now();
    auto polygons = flatten(moved(path, shift));

    if (auto box = boxRouteOf(path, polygons))
    {
        auto frame = getPlace().framePlace();
        auto coverage = boxCoverage(*box, clipRect, frame, shadowedClip);
        stats.edgeSeconds += secondsSince(started);
        coverBox(coverage, how, frame.box);
        return;
    }

    auto edges = edgesInTarget(std::move(polygons));
    stats.edgeSeconds += secondsSince(started);
    readClip(how, false);
    coverEdges(edges, rule, how, targetBox());
}

// A rectangle route's coverage, within the clip already while that is a rect.
void ComputeCanvas::coverBox(const RectCoverage& coverage,
                             Paint how,
                             const PixelBox& frame)
{
    if (!layers.empty())
        layers.back().holdsBox = true;

    if (!clipRect)
        readClip(how, true);

    coverRect(coverage, how, frame);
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

void ComputeCanvas::drawRect(const Rect& rect,
                             Paint how,
                             const std::optional<PixelBox>& shadowedClip,
                             const ShadowShift& shift)
{
    auto started = Time::Instant::now();
    auto shape = rect;

    if (shadowedClip)
    {
        shape = quantizedFillRect(rect);
        shape.x += shift.right;
        shape.y += shift.up;
    }

    auto frame = getPlace().framePlace();
    auto coverage = rectCoverage(shape, clipRect, frame, shadowedClip);
    stats.edgeSeconds += secondsSince(started);
    coverBox(coverage, how, frame.box);
}

void ComputeCanvas::drawGlyph(const Path& outline,
                              const GlyphStyle& style,
                              Point pen,
                              Paint how)
{
    auto place = getPlace();

    if (place.isEmpty())
        return;

    auto started = Time::Instant::now();
    auto origin = glyphOrigin(place.toBitmap().apply(pen), style.size);
    auto edges = buildEdgePieces(
        glyphContours(outline, style, origin), place.width(), place.height());
    stats.edgeSeconds += secondsSince(started);
    readClip(how, false);
    coverEdges(edges, FillRule::nonZero, how, place.box);
}

namespace
{
// The part of a mask within its texture and `area`; no box when there is none.
MaskPiece visiblePiece(const MaskPlacement& mask,
                       const GPU::Texture& texture,
                       const PixelBox& area)
{
    auto toSourceX = (std::int64_t) mask.sourceLeft - mask.left;
    auto toSourceY = (std::int64_t) mask.sourceTop - mask.top;
    auto left =
        std::max({(std::int64_t) mask.left, -toSourceX, (std::int64_t) area.left});
    auto top =
        std::max({(std::int64_t) mask.top, -toSourceY, (std::int64_t) area.top});
    auto right = std::min({(std::int64_t) mask.left + mask.width,
                           texture.width() - toSourceX,
                           (std::int64_t) area.right});
    auto bottom = std::min({(std::int64_t) mask.top + mask.height,
                            texture.height() - toSourceY,
                            (std::int64_t) area.bottom});

    if (left >= right || top >= bottom)
        return {};

    return {{(int) left, (int) top, (int) right, (int) bottom},
            (int) (left + toSourceX),
            (int) (top + toSourceY)};
}

Vector<MaskPiece> visiblePieces(const Vector<MaskPlacement>& masks,
                                const GPU::Texture& texture,
                                const PixelBox& area)
{
    auto pieces = Vector<MaskPiece> {};

    for (const auto& mask: masks)
        if (auto piece = visiblePiece(mask, texture, area); piece.box != PixelBox {})
            pieces.add(piece);

    return pieces;
}

PaintCall copyOf(const GPU::Texture& texture)
{
    auto copy = PaintCall {};
    copy.kind = PaintKind::maskCopy;
    copy.texture = &texture;
    return copy;
}

// An image's own alpha and samples, so of `how` its alpha and blend mode alone.
double alphaOf(const ComputeCanvas::Paint& how)
{
    return (how.color >> 24u) / 255.0;
}

struct PixelRange
{
    int first = 0;
    int end = 0;
};

// The pixels whose centres lie from `start` up to `end`, cut to [first, last): what a
// rasterizer that snaps to 1/256 of a pixel covers.
PixelRange coveredPixels(double start, double end, int first, int last)
{
    auto pixelFrom = [&](double edge)
    {
        constexpr auto steps = 256.0;
        auto snapped = std::round(edge * steps) / steps;
        auto pixel = std::ceil(snapped - 0.5);
        return (int) std::clamp(pixel, (double) first, (double) last);
    };
    return {pixelFrom(start), pixelFrom(end)};
}

PixelBox coveredPixels(const Rect& rect, const PixelBox& area)
{
    auto across = coveredPixels(rect.x, rect.x + rect.width, area.left, area.right);
    auto down = coveredPixels(rect.y, rect.y + rect.height, area.top, area.bottom);

    if (across.first >= across.end || down.first >= down.end)
        return {};

    return {across.first, down.first, across.end, down.end};
}

float uvWithinReach(double value)
{
    constexpr auto farthest = 1e9;
    return (float) std::clamp(value, -farthest, farthest);
}

// The mip level is the one a fragment shader's `sample` finds: the log2 of the texels
// a pixel steps over, along the axis that steps farther.
float mipLevelOf(double texelsPerPixel, const GPU::Texture& texture)
{
    auto lastLevel = std::max(texture.mipLevels() - 1, 0);
    auto level = std::log2(std::max(texelsPerPixel, 1.0));
    return (float) std::min(level, (double) lastLevel);
}

PixelSampling samplingOf(const SampledImage& image,
                         const GPU::Texture& texture,
                         const PixelBox& drawn)
{
    const auto& [source, destination, tint, mix, texelAlpha, transform, isSmooth] =
        image;
    auto acrossStep = source.width / destination.width;
    auto downStep = source.height / destination.height;
    auto left = source.x + (drawn.left + 0.5 - destination.x) * acrossStep;
    auto top = source.y + (drawn.top + 0.5 - destination.y) * downStep;
    auto width = (double) texture.width();
    auto height = (double) texture.height();
    auto texelsPerPixel = std::max(std::abs(acrossStep), std::abs(downStep));

    return {.firstUV = {uvWithinReach(left / width), uvWithinReach(top / height)},
            .step = {uvWithinReach(acrossStep / width),
                     uvWithinReach(downStep / height)},
            .level = mipLevelOf(texelsPerPixel, texture),
            .tint = tint,
            .mix = {mix[0], mix[1], mix[2], std::clamp(mix[3], 0.f, 1.f)},
            .isOpaque = texelAlpha == TexelAlpha::opaque};
}

struct UVRange
{
    double least = 0.0;
    double greatest = 1.0;
};

// Keeps the filter's reach within [start, start + length) texels of `size`, at both mip
// levels it mixes; the sampler itself clamps at the texture's edges.
UVRange uvWithinSource(double start, double length, int size, float level)
{
    constexpr auto leastMixedLevel = 1.f / 256.f;
    auto coarserLevel = (int) std::ceil(level - leastMixedLevel);
    auto halfTexel = 0.5 / std::max(size >> coarserLevel, 1);
    auto from = std::clamp(std::min(start, start + length) / size, 0.0, 1.0);
    auto to = std::clamp(std::max(start, start + length) / size, 0.0, 1.0);
    auto least = from > 0.0 ? from + halfTexel : 0.0;
    auto greatest = to < 1.0 ? to - halfTexel : 1.0;

    if (least > greatest)
        least = greatest = (from + to) / 2.0;

    return {least, greatest};
}
} // namespace

// A transformed rectangle in canvas pixels from the top left: the image of its first
// corner and of its sides.
struct ImageQuad
{
    Point corner;
    Point across;
    Point down;
};

namespace
{
ImageQuad quadOf(const SampledImage& image)
{
    const auto& destination = image.destination;
    const auto& transform = image.transform;

    return {transform.apply({destination.x, destination.y}),
            {transform.a * destination.width, transform.b * destination.width},
            {transform.c * destination.height, transform.d * destination.height}};
}

// Less than half of what a rasterizer that snaps to 1/256 of a pixel can tell.
bool isStraightWithin(double slant)
{
    constexpr auto leastSlant = 1.0 / 1024.0;
    return std::abs(slant) < leastSlant;
}

bool isUpright(const ImageQuad& quad)
{
    return isStraightWithin(quad.across.y) && isStraightWithin(quad.down.x);
}

bool isQuarterTurn(const ImageQuad& quad)
{
    return isStraightWithin(quad.across.x) && isStraightWithin(quad.down.y);
}

// A side that runs backwards mirrors the source.
SampledImage uprightImage(const SampledImage& image, const ImageQuad& quad)
{
    auto upright = image;
    auto& [source, destination, tint, mix, texelAlpha, transform, isSmooth] =
        upright;
    destination = {quad.corner.x, quad.corner.y, quad.across.x, quad.down.y};
    transform = {};

    if (destination.width < 0.0)
    {
        destination.x += destination.width;
        destination.width = -destination.width;
        source.x += source.width;
        source.width = -source.width;
    }

    if (destination.height < 0.0)
    {
        destination.y += destination.height;
        destination.height = -destination.height;
        source.y += source.height;
        source.height = -source.height;
    }

    return upright;
}

Array<Point, 4> cornersOf(const ImageQuad& quad)
{
    const auto& [corner, across, down] = quad;
    return {corner,
            {corner.x + across.x, corner.y + across.y},
            {corner.x + across.x + down.x, corner.y + across.y + down.y},
            {corner.x + down.x, corner.y + down.y}};
}

bool hasFiniteCorners(const ImageQuad& quad)
{
    auto corners = cornersOf(quad);
    auto isFinitePoint = [](const Point& point) { return isFinite(point); };
    return std::all_of(corners.begin(), corners.end(), isFinitePoint);
}

Rect boundsOf(const ImageQuad& quad)
{
    const auto& [corner, across, down] = quad;
    auto left = corner.x + std::min(across.x, 0.0) + std::min(down.x, 0.0);
    auto top = corner.y + std::min(across.y, 0.0) + std::min(down.y, 0.0);
    return {left,
            top,
            std::abs(across.x) + std::abs(down.x),
            std::abs(across.y) + std::abs(down.y)};
}

Path outlineOf(const ImageQuad& quad, int canvasHeight)
{
    auto fromBottom = [&](const Point& point)
    { return Point {point.x, canvasHeight - point.y}; };
    auto corners = cornersOf(quad);
    auto path = Path {};
    path.moveTo(fromBottom(corners[0]));

    for (auto i = 1; i < corners.size(); ++i)
        path.lineTo(fromBottom(corners[i]));

    path.close();
    return path;
}

// Pixels to shares of a quad's sides; none for a quad of no area.
std::optional<Transform> sharesOf(const ImageQuad& quad)
{
    const auto& [corner, across, down] = quad;
    auto acrossSize = std::max(std::abs(across.x), std::abs(across.y));
    auto downSize = std::max(std::abs(down.x), std::abs(down.y));

    if (acrossSize == 0.0 || downSize == 0.0)
        return std::nullopt;

    auto u = Point {across.x / acrossSize, across.y / acrossSize};
    auto v = Point {down.x / downSize, down.y / downSize};
    auto area = u.x * v.y - u.y * v.x;

    if (area == 0.0)
        return std::nullopt;

    return Transform {v.y / area / acrossSize,
                      -u.y / area / downSize,
                      -v.x / area / acrossSize,
                      u.x / area / downSize,
                      0.0,
                      0.0};
}

// None where the quad has no area or its sampling no finite numbers.
std::optional<PixelSampling> samplingOf(const SampledImage& image,
                                        const ImageQuad& quad,
                                        const GPU::Texture& texture,
                                        const PixelBox& drawn,
                                        bool keepsToSource)
{
    auto toShares = sharesOf(quad);

    if (!toShares)
        return std::nullopt;

    const auto& source = image.source;
    const auto& mix = image.mix;
    auto toTexels = Transform {.a = toShares->a * source.width,
                               .b = toShares->b * source.height,
                               .c = toShares->c * source.width,
                               .d = toShares->d * source.height,
                               .tx = 0.0,
                               .ty = 0.0};
    auto first = toTexels.apply(
        {drawn.left + 0.5 - quad.corner.x, drawn.top + 0.5 - quad.corner.y});

    if (!isFinite(toTexels) || !isFinite(first))
        return std::nullopt;

    auto width = (double) texture.width();
    auto height = (double) texture.height();
    auto toUV = [&](double x, double y)
    { return Array {uvWithinReach(x / width), uvWithinReach(y / height)}; };
    auto texelsPerPixel = std::max(std::hypot(toTexels.a, toTexels.b),
                                   std::hypot(toTexels.c, toTexels.d));
    auto level = mipLevelOf(texelsPerPixel, texture);
    auto columns = UVRange {};
    auto rows = UVRange {};

    if (keepsToSource)
    {
        columns = uvWithinSource(source.x, source.width, texture.width(), level);
        rows = uvWithinSource(source.y, source.height, texture.height(), level);
    }

    return PixelSampling {
        .firstUV = toUV(source.x + first.x, source.y + first.y),
        .step = toUV(toTexels.a, toTexels.b),
        .downStep = toUV(toTexels.c, toTexels.d),
        .leastUV = {(float) columns.least, (float) rows.least},
        .greatestUV = {(float) columns.greatest, (float) rows.greatest},
        .level = level,
        .tint = image.tint,
        .mix = {mix[0], mix[1], mix[2], std::clamp(mix[3], 0.f, 1.f)},
        .isOpaque = image.texelAlpha == TexelAlpha::opaque};
}
} // namespace

void ComputeCanvas::drawMasks(const GPU::Texture& texture,
                              const Vector<MaskPlacement>& masks,
                              const Paint& how)
{
    if (targetBox() == PixelBox {})
        return;

    auto paint = PaintCall {};
    paint.how = how;
    readClip(paint.how, false);
    drawPieces(
        copyOf(texture), visiblePieces(masks, texture, drawableBox()), paint, true);
}

PaintCall ComputeCanvas::imagePaint(const Paint& how, const PixelBox& box)
{
    auto paint = PaintCall {};
    paint.kind = PaintKind::image;
    paint.samplesAreStraight = true;
    blendThroughClip(paint, alphaOf(how), (BlendMode) how.blend, box, true);
    return paint;
}

void ComputeCanvas::drawTexels(const GPU::Texture& texture,
                               const Vector<MaskPlacement>& texels,
                               const Paint& how)
{
    auto mode = (BlendMode) how.blend;

    auto drawWithin = [&](const PixelBox& box, const Vector<MaskPlacement>& parts)
    {
        drawPieces(copyOf(texture),
                   visiblePieces(parts, texture, drawableBox()),
                   imagePaint(how, box),
                   mode == BlendMode::normal);
    };

    if (targetBox() == PixelBox {})
        return;

    if (mode == BlendMode::normal)
    {
        drawWithin(targetBox(), texels);
        return;
    }

    for (const auto& placement: texels)
    {
        auto box = visiblePiece(placement, texture, targetBox()).box;

        if (box != PixelBox {})
            drawWithin(box, {placement});
    }
}

// For what the texture shows of an image that is finite and not empty.
void ComputeCanvas::drawSampled(const GPU::Texture& texture,
                                const SampledImage& image,
                                const Paint& how)
{
    auto drawn = coveredPixels(image.destination, drawableBox());

    if (drawn == PixelBox {})
        return;

    auto isStraight = image.texelAlpha == TexelAlpha::straight;
    auto sample = copyOf(texture);
    sample.kind =
        isStraight ? PaintKind::textureSample : PaintKind::premultipliedSample;
    sample.sampling = samplingOf(image, texture, drawn);
    paintSampled(sample, drawn, how);
}

// As drawSampled, for a finite quad that is not upright.
void ComputeCanvas::drawSampledQuad(const GPU::Texture& texture,
                                    const SampledImage& image,
                                    const ImageQuad& quad,
                                    const Paint& how)
{
    auto isStraight = image.texelAlpha == TexelAlpha::straight;
    auto isTurned = isQuarterTurn(quad);
    auto sample = copyOf(texture);
    sample.kind = isStraight ? PaintKind::transformedTextureSample
                             : PaintKind::transformedPremultipliedSample;

    auto paintWithin = [&](const PixelBox& drawn)
    {
        if (drawn == PixelBox {})
            return;

        if (auto sampling = samplingOf(image, quad, texture, drawn, !isTurned))
        {
            sample.sampling = *sampling;
            paintSampled(sample, drawn, how);
        }
    };

    auto bounds = boundsOf(quad);

    if (isTurned)
    {
        paintWithin(coveredPixels(bounds, drawableBox()));
        return;
    }

    auto fromBottom = Rect {
        bounds.x, height - (bounds.y + bounds.height), bounds.width, bounds.height};
    auto visible = drawableBox();
    auto touched =
        intersectBoxes(wholePixelsOf(fromBottom, visible, height), visible);

    if (touched == PixelBox {} || !sharesOf(quad))
        return;

    if (!image.hasSmoothEdges)
    {
        paintWithin(touched);
        return;
    }

    save();
    clipRows(outlineOf(quad, height), FillRule::nonZero, touched);
    paintWithin(intersectBoxes(touched, drawableBox()));
    restore();
}

void ComputeCanvas::paintSampled(const PaintCall& sample,
                                 const PixelBox& drawn,
                                 const Paint& how)
{
    auto paint = imagePaint(how, drawn);
    paint.samplesAreStraight = sample.kind == PaintKind::textureSample
                               || sample.kind == PaintKind::transformedTextureSample;

    drawPieces(sample,
               {MaskPiece {drawn}},
               paint,
               (BlendMode) how.blend == BlendMode::normal);
}

PixelBox ComputeCanvas::drawableBox() const
{
    return hasClip ? intersectBoxes(targetBox(), slots[clipSlot].support)
                   : targetBox();
}

// `copy` and `paint` lack only what places them. Pieces that share windows must blend
// as nothing where a word is 0.
void ComputeCanvas::drawPieces(const PaintCall& copy,
                               const Vector<MaskPiece>& pieces,
                               const PaintCall& paint,
                               bool sharesWindows)
{
    if (!layers.empty())
        layers.back().holdsMasks = true;

    if (pieces.empty())
        return;

    auto ink = pieces[0].box;

    for (const auto& piece: pieces)
        ink = boxAround(ink, piece.box);

    ++(paint.kind == PaintKind::image ? stats.images : stats.fills);
    inkTarget(ink);

    auto plan = MaskPlan {sharesWindows};
    auto side = MaskPlan::largestSide(limits.submissionFuel);

    auto addTile = [&](const MaskPiece& piece, int left, int top)
    {
        const auto& box = piece.box;
        auto tile = MaskPiece {{left,
                                top,
                                std::min(box.right, left + side),
                                std::min(box.bottom, top + side)},
                               piece.sourceLeft + (left - box.left),
                               piece.sourceTop + (top - box.top)};

        if (plan.add(tile, limits.submissionFuel))
            return;

        enqueuePieces(copy, plan, paint);
        plan = MaskPlan {sharesWindows};
        plan.add(tile, limits.submissionFuel);
    };

    for (const auto& piece: pieces)
        for (auto top = piece.box.top; top < piece.box.bottom; top += side)
            for (auto left = piece.box.left; left < piece.box.right; left += side)
                addTile(piece, left, top);

    enqueuePieces(copy, plan, paint);
}

void ComputeCanvas::enqueuePieces(PaintCall copy,
                                  MaskPlan& plan,
                                  const PaintCall& how)
{
    constexpr auto copyAndClear = 2;
    plan.finish();
    const auto& windows = plan.getWindows();
    auto isImage = how.kind == PaintKind::image;
    auto uploadedWords = (std::int64_t) plan.pieceCount() * MaskPlan::recordWords;
    auto widthOfWindow = [](const MaskPlan::Window& window)
    { return window.box.right - window.box.left; };
    auto rowsOfWindow = [](const MaskPlan::Window& window)
    { return window.box.bottom - window.box.top; };

    if (isImage)
        for (const auto& window: windows)
            uploadedWords +=
                unscaledImageWords(widthOfWindow(window), rowsOfWindow(window));

    auto& b = *batch;

    if (b.paints.size() + windows.size() + copyAndClear > batchPaints
        || b.paintPixels + plan.fuel() > limits.submissionFuel
        || b.uploaded.size() + uploadedWords > batchImageWords)
        flush();

    if (plan.needsClear())
    {
        auto clear = PaintCall {};
        clear.kind = PaintKind::clearCoverage;
        clear.first = b.coverageWords;
        clear.count = plan.coverageWordCount();
        b.paints.add(clear);
    }

    copy.base = (std::uint32_t) b.uploaded.size();
    copy.records = (std::uint32_t) plan.pieceCount();
    copy.count = plan.texelCount();
    plan.addRecords(b.uploaded, b.coverageWords);
    b.paints.add(copy);

    for (const auto& window: windows)
    {
        auto paint = how;
        paint.target = targetPixels();
        auto texelsAt = (std::uint32_t) (b.coverageWords + window.coverageBase);
        paint.windowLeft = window.box.left;
        paint.windowTop = window.box.top;
        paint.windowWidth = widthOfWindow(window);
        paint.windowRows = rowsOfWindow(window);
        paint.base = texelsAt;
        paintBox(paint, window.box);

        if (isImage)
        {
            paint.base = (std::uint32_t) b.uploaded.size();
            paint.samplesBase = texelsAt;
            paint.samplesAcross = paint.windowWidth;
            addUnscaledImageWords(b.uploaded, paint.windowWidth, paint.windowRows);
        }

        b.paints.add(paint);
    }

    b.coverageWords += plan.coverageWordCount();
    b.paintPixels += plan.fuel();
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
                               Paint how,
                               const std::optional<PixelBox>& shadowedClip,
                               const ShadowShift& shift)
{
    auto place = getPlace();
    auto device = deviceStroke(path, style, transform);

    if (!device || place.isEmpty())
        return;

    if (!device->thin)
        drawPath(device->outline, FillRule::nonZero, how, shadowedClip, shift);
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
    auto started = Time::Instant::now();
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

    readClip(how, false);
    auto top = boxHeight - 1 - topRow;
    inkTarget({place.box.left + left,
               place.box.top + top,
               place.box.left + left + columns,
               place.box.top + top + rows});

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
        auto started = Time::Instant::now();

        if (shape.box)
        {
            auto coverage = coverageOfBox(*shape.box, boxWidth, boxHeight);
            stats.edgeSeconds += secondsSince(started);
            coverRect(coverage, ribbon, box, fromRow, toRow);
            continue;
        }

        auto edges = buildEdgePieces(shape.polygons, boxWidth, boxHeight);
        stats.edgeSeconds += secondsSince(started);
        coverEdges(edges, FillRule::nonZero, ribbon, box, fromRow, toRow);
    }

    auto planned = Time::Instant::now();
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
        auto uploadStarted = Time::Instant::now();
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
        auto uploadStarted = Time::Instant::now();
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
    clipRows(path, rule, targetBox());
}

void ComputeCanvas::clipRows(const Path& path, FillRule rule, const PixelBox& area)
{
    auto started = Time::Instant::now();
    auto polygons = flatten(path);
    auto box = boxRouteOf(path, polygons);
    coverTargetWithClip();
    auto source = clipSlot;
    auto slot = clipSlot;
    auto frame = clipSlot < 0 ? targetFrame() : slots[clipSlot].frame;

    // A slot no saved clip shares is written in place; otherwise a free one.
    if (clipSlot < 0 || slots[clipSlot].uses > 1)
    {
        slot = freeSlot(frame);

        if (slot < 0)
        {
            spillSaved(clipSlot);
            slot = clipSlot;
        }
        else
        {
            ++slots[slot].uses;
            release(clipSlot);
        }
    }

    clipSlot = slot;
    clipSteps = std::make_shared<const ClipStep>(
        ClipStep {path, rule, targetBox(), targetFrame(), clipSteps});
    auto framePlace = BitmapPlace {frame, frame, width, height};
    auto how =
        Paint {.mode = hasClip ? PaintKernel::clipMode : PaintKernel::setClipMode,
               .clipBase = baseOf(slot),
               .sourceClipBase = baseOf(source),
               .clipWidth = widthOf(slot)};

    if (box)
        clipExtent.addBox(clipBoundsOf(polygons[0]));
    else
        clipExtent.addPath(polygons);

    if (box && (!hasClip || clipRect))
    {
        clipRect = clipExtent.getBoxes();
        auto coverage = rectCoverage(*clipRect, framePlace);
        stats.edgeSeconds += secondsSince(started);
        hasClip = true;
        how.mode = PaintKernel::setClipMode;
        coverRect(coverage, how, frame);
        return;
    }

    clipRect.reset();
    hasClip = true;

    if (box)
    {
        auto coverage = boxCoverage(*box, {}, framePlace, {});
        stats.edgeSeconds += secondsSince(started);
        coverRect(coverage, how, frame);
        return;
    }

    auto edges = edgesInTarget(std::move(polygons));
    auto bottom = targetBox().bottom;
    stats.edgeSeconds += secondsSince(started);
    coverEdges(
        edges, rule, how, targetBox(), bottom - area.bottom, bottom - area.top);
}

void ComputeCanvas::save()
{
    savedClips.add({.hasClip = hasClip,
                    .slot = clipSlot,
                    .words = {},
                    .frame = {},
                    .rect = clipRect,
                    .extent = clipExtent,
                    .steps = clipSteps});

    if (clipSlot >= 0)
        ++slots[clipSlot].uses;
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

    clipSlot = freeSlot(saved.frame);
    require(clipSlot >= 0, "eacp-canvas-gpu: no clip slot to restore into");
    auto& slot = slots[clipSlot];
    ++slot.uses;
    flush();
    engine->writeClip(slot.first, *saved.words);
    slot.support = slot.frame;
}

// Of canvas pixel (0, 0), wrapping at 2^32.
std::uint32_t ComputeCanvas::baseOf(int slot) const
{
    if (slot < 0)
        return 0u;

    const auto& frame = slots[slot].frame;
    return (std::uint32_t) slots[slot].first
           - (std::uint32_t) frame.top * widthOf(slot) - (std::uint32_t) frame.left;
}

std::uint32_t ComputeCanvas::widthOf(int slot) const
{
    if (slot < 0)
        return (std::uint32_t) width;

    const auto& frame = slots[slot].frame;
    return (std::uint32_t) (frame.right - frame.left);
}

void ComputeCanvas::release(int slot)
{
    if (slot >= 0)
        --slots[slot].uses;
}

// ClipRegion's clip in another frame: a rect's coverage drawn again, any other's
// kept where it had it and 0 elsewhere.
void ComputeCanvas::coverTargetWithClip()
{
    if (!hasClip || holds(slots[clipSlot].frame, targetBox()))
        return;

    auto frame = targetFrame();
    auto source = clipSlot;
    clipSlot = freeSlot(frame);
    require(clipSlot >= 0, "eacp-canvas-gpu: no clip slot for a wider target");
    ++slots[clipSlot].uses;

    auto how = Paint {.mode = PaintKernel::setClipMode,
                      .clipBase = baseOf(clipSlot),
                      .clipWidth = widthOf(clipSlot)};

    if (clipRect)
    {
        auto framePlace = BitmapPlace {frame, frame, width, height};
        coverRect(rectCoverage(*clipRect, framePlace), how, frame);
    }
    else
    {
        auto support = slots[source].support;
        auto copy = PaintCall {};
        copy.blurSource = BlurSource::clip;
        auto paint = PaintCall {};
        paint.how = how;
        enqueueCast({baseOf(source), widthOf(source), 0u, support},
                    copy,
                    {},
                    shadowWeights(0),
                    frame,
                    paint,
                    {});
        slots[clipSlot].support = intersectBoxes(support, frame);
    }

    release(source);
}

// A slot no clip uses: an unused one, else a new one while the slots stay
// within limits.clipSlotWords, else the oldest saved slot other than the current
// clip's, read back to the CPU, and a new one past the limit where no slot is
// large enough.
int ComputeCanvas::freeSlot(const PixelBox& frame)
{
    auto words = std::max<std::int64_t>(pixelCountOf(frame), 1);

    for (auto slot = 0; slot < slots.size(); ++slot)
        if (slots[slot].uses == 0 && slots[slot].capacity >= words)
        {
            setSlotFrame(slot, frame);
            return slot;
        }

    auto added = slots.size();
    auto room = std::min<std::int64_t>((limits.clipSlotWords - clipWords) / words,
                                       largestSlotCount - added);

    if (room > 0)
    {
        addSlots((int) std::min<std::int64_t>(room, added), words);
        setSlotFrame(added, frame);
        return added;
    }

    for (const auto& saved: savedClips)
        if (saved.slot >= 0 && saved.slot != clipSlot
            && slots[saved.slot].capacity >= words)
        {
            auto slot = saved.slot;
            spillSaved(slot);
            setSlotFrame(slot, frame);
            return slot;
        }

    if (clipSlot >= 0 && slots[clipSlot].frame == frame)
        return -1;

    addSlots(1, words);
    setSlotFrame(added, frame);
    return added;
}

void ComputeCanvas::addSlots(int count, std::int64_t words)
{
    for (auto i = 0; i < count; ++i)
    {
        auto& slot = slots.create();
        slot.first = clipWords;
        slot.capacity = words;
        clipWords += words;
    }

    engine->growClip(clipWords);
    stats.clipSlots = slots.size();
}

void ComputeCanvas::setSlotFrame(int slot, const PixelBox& frame)
{
    if (slots[slot].frame == frame)
        return;

    auto clear = PaintCall {};
    clear.how = {.mode = PaintKernel::setClipMode,
                 .clipBase = baseOf(slot),
                 .clipWidth = widthOf(slot)};
    paintBox(clear, slots[slot].support);
    enqueuePixels(clear);
    slots[slot].frame = frame;
    slots[slot].support = {};
}

// Moves every saved clip in `slot` to the CPU.
void ComputeCanvas::spillSaved(int slot)
{
    flush();
    const auto& frame = slots[slot].frame;
    auto words = engine->readClip(slots[slot].first, (int) pixelCountOf(frame));
    ++stats.clipSpills;

    for (auto& saved: savedClips)
        if (saved.slot == slot)
        {
            saved.slot = -1;
            saved.words = words;
            saved.frame = frame;
            --slots[slot].uses;
        }
}

GradientPaint ComputeCanvas::gradientPaint(double globalAlpha,
                                           BlendMode mode,
                                           const Shadow* shadow) const
{
    auto place = getPlace();
    auto paint =
        GradientPaint {.clipped = hasClip, .globalAlpha = globalAlpha, .mode = mode};
    auto clipBox = clipPixelBox();

    if (clipBox)
        paint.clipBox = place.toBitmap(*clipBox);

    if (clipBox && shadow != nullptr)
        paint.shadowBox = place.toBitmap(shadowedShapeBox(*clipBox, *shadow));

    return paint;
}

void ComputeCanvas::drawGradient(const GradientDraw& draw)
{
    ++stats.gradients;

    auto box = targetBox();
    auto how = Paint {};
    inkTarget({box.left + draw.rect.left,
               box.top + draw.rect.top,
               box.left + draw.rect.right,
               box.top + draw.rect.bottom});
    readClip(how, false);
    how.clipBase +=
        (std::uint32_t) box.top * how.clipWidth + (std::uint32_t) box.left;
    enqueueGradient(draw, targetPixels(), how);
}

// A gradient's shadow through the clip, from its colours on a surface of their own.
void ComputeCanvas::castGradient(const GradientDraw& caster,
                                 const Shadow& shadow,
                                 const Paint& shadowInk)
{
    auto clipBox = clipPixelBox();

    if (!clipBox)
        return;

    ++stats.shadows;
    auto weights = shadowWeights(shadowRadius(shadow.blur));
    auto target = targetBox();
    auto drawn = PixelBox {target.left + caster.rect.left,
                           target.top + caster.rect.top,
                           target.left + caster.rect.right,
                           target.top + caster.rect.bottom};
    auto box = intersectBoxes(drawn, shadowCasterBox(*clipBox, shadow, weights));

    if (box == PixelBox {})
        return;

    auto layer = Layer {.box = box, .frame = box, .ink = box};
    storeLayer(layer, box);
    auto colours = caster;
    colours.rect = getPlace().toBitmap(box);
    enqueueGradient(colours, pixelsOf(layer), {});
    castShadow(layer, shadowShiftOf(shadow), weights, *clipBox, shadowInk, false);
    surfaces[layer.surface].isFree = true;
}

// A gradient joins the batch like a fill, its pixels costing pixelCost each;
// beyond one submission it runs alone in planGradientSubmissions' ranges.
// `how.clipBase` is the clip's word at the corner of the target's box.
void ComputeCanvas::enqueueGradient(const GradientDraw& draw,
                                    const TargetPixels& target,
                                    const Paint& how)
{
    auto pixels = (std::int64_t) (draw.rect.right - draw.rect.left)
                  * (draw.rect.bottom - draw.rect.top);

    if (pixels <= 0)
        return;

    auto box = targetBox();
    auto call = PaintCall {};
    call.kind = PaintKind::gradient;
    call.target = target;
    call.target.base +=
        (std::uint32_t) box.top * target.width + (std::uint32_t) box.left;
    call.how = how;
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
        auto uploadStarted = Time::Instant::now();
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

template <typename Sampler>
void ComputeCanvas::drawImage(Sampler& sampler,
                              bool isWhole,
                              double globalAlpha,
                              BlendMode mode)
{
    ++stats.images;
    const auto& drawn = sampler.getPixelBox();

    if (drawn == PixelBox {})
        return;

    auto corner = targetBox();
    auto image = PixelBox {corner.left + drawn.left,
                           corner.top + drawn.top,
                           corner.left + drawn.right,
                           corner.top + drawn.bottom};
    coverTargetWithClip();
    auto box = hasClip ? intersectBoxes(image, slots[clipSlot].support) : image;

    if (box == PixelBox {})
        return;

    inkTarget(box);

    auto call = PaintCall {};
    call.target = targetPixels();
    call.windowLeft = image.left;
    call.windowTop = image.top;
    call.windowWidth = image.right - image.left;
    call.windowRows = image.bottom - image.top;
    blendThroughClip(call, globalAlpha, mode, image, isWhole);
    paintBox(call, box);

    auto uploadStarted = Time::Instant::now();
    auto plan = planImage(sampler);
    call.kind = plan.isTransformed ? PaintKind::transformedImage : PaintKind::image;
    stats.uploadSeconds += secondsSince(uploadStarted);
    enqueueImage(call, plan);
}

// An image joins the batch with its words and reductions, or beyond one submission's
// fuel or words runs alone.
void ComputeCanvas::enqueueImage(PaintCall call, ImagePlan& plan)
{
    auto& b = *batch;
    auto fuel = plan.reductionFuel(limits) + call.count;
    auto runsAlone =
        fuel > limits.submissionFuel || plan.words.size() > batchImageWords;

    if (runsAlone || b.paints.size() + plan.passes.size() >= batchPaints
        || b.paintPixels + fuel > limits.submissionFuel
        || b.uploaded.size() + plan.words.size() > batchImageWords)
        flush();

    call.base = (std::uint32_t) b.uploaded.size();
    plan.moveBy(call.base, (std::uint32_t) b.coverageWords);
    call.uploaded = plan.passes.empty();
    call.samplesAreStraight = call.uploaded;
    call.samplesBase = plan.samplesBase;
    call.samplesAcross = plan.samplesAcross;
    auto reductions = Vector<PaintCall> {};

    for (const auto& pass: plan.passes)
    {
        auto reduction = PaintCall {};
        reduction.kind = reductions.empty() ? PaintKind::firstReduction
                                            : PaintKind::secondReduction;
        reduction.reduction = pass;
        reduction.count = pass.count;
        reductions.add(reduction);
    }

    if (runsAlone)
    {
        auto uploadStarted = Time::Instant::now();
        engine->upload({}, {}, 0, 0, plan.reducedWords, plan.words, {});
        stats.uploadSeconds += secondsSince(uploadStarted);

        for (const auto& reduction: reductions)
            paintInParts(reduction, reduction.reduction.threadCost(limits));

        paintInParts(call);
        return;
    }

    for (auto word: plan.words)
        b.uploaded.add(word);

    for (const auto& reduction: reductions)
        b.paints.add(reduction);

    b.paints.add(call);
    b.coverageWords += plan.reducedWords;
    b.paintPixels += fuel;
}

Vector<std::uint32_t> ComputeCanvas::readPixels() const
{
    flush();
    settle(*engine, stats);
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
    state.fill = {Canvas::unitInterval(red),
                  Canvas::unitInterval(green),
                  Canvas::unitInterval(blue),
                  Canvas::unitInterval(alpha)};
}

void ComputeColorCanvas::setStrokeColor(double red,
                                        double green,
                                        double blue,
                                        double alpha)
{
    state.stroke = {Canvas::unitInterval(red),
                    Canvas::unitInterval(green),
                    Canvas::unitInterval(blue),
                    Canvas::unitInterval(alpha)};
}

void ComputeColorCanvas::setAlpha(double alpha)
{
    state.globalAlpha = Canvas::unitInterval(alpha);
}

void ComputeColorCanvas::setBlendMode(BlendMode mode)
{
    state.mode = mode;
}

void ComputeColorCanvas::setShadow(
    Point offset, double blur, double red, double green, double blue, double alpha)
{
    state.shadow = Shadow {offset,
                           blur,
                           Canvas::unitInterval(red),
                           Canvas::unitInterval(green),
                           Canvas::unitInterval(blue),
                           Canvas::unitInterval(alpha)};
}

void ComputeColorCanvas::clearShadow()
{
    state.shadow.reset();
}

namespace
{
bool isVisible(const Shadow& shadow, double casterAlpha)
{
    return (float) (shadow.alpha * casterAlpha) * 255.0f >= 1.0f;
}
} // namespace

bool ComputeColorCanvas::castsShadow() const
{
    return state.shadow && isVisible(*state.shadow, 1.0);
}

// ColorCanvas::draw. A clearing fill casts whatever its own alpha.
template <typename Shape>
void ComputeColorCanvas::draw(const Shape& shape, const Ink& ink, bool isFill)
{
    if (!state.shadow || !(state.shadow->alpha > 0.0))
    {
        shape(paint(ink), std::nullopt, {});
        return;
    }

    const auto& shadow = *state.shadow;
    auto isClearingFill = isFill && state.mode == BlendMode::clear;
    auto castingAlpha = isClearingFill ? 1.0 : ink.alpha * state.globalAlpha;
    auto shadowInk = std::optional<ComputeCanvas::Paint> {};

    if (isVisible(shadow, castingAlpha))
        shadowInk =
            paint({shadow.red, shadow.green, shadow.blue, shadow.alpha * ink.alpha});

    canvas.drawWithShadow(shape, shadow, paint(ink), shadowInk);
}

// The colour premultiplied once on the CPU, as ColorCanvas does, and packed
// red in the low byte.
ComputeCanvas::Paint ComputeColorCanvas::paint(const Ink& ink) const
{
    auto source =
        premultiply(ink.red, ink.green, ink.blue, ink.alpha * state.globalAlpha);
    return {.mode = PaintKernel::colorMode,
            .color = packedPixel(source),
            .blend = blendNumber(state.mode)};
}

void ComputeColorCanvas::fill(const Path& path, FillRule rule)
{
    auto shape = [&](const ComputeCanvas::Paint& how,
                     const std::optional<PixelBox>& shadowedClip,
                     const ShadowShift& shift)
    { canvas.drawPath(path, rule, how, shadowedClip, shift); };
    draw(shape, state.fill, true);
}

void ComputeColorCanvas::fillRect(const Rect& rect)
{
    auto shape = [&](const ComputeCanvas::Paint& how,
                     const std::optional<PixelBox>& shadowedClip,
                     const ShadowShift& shift)
    { canvas.drawRect(rect, how, shadowedClip, shift); };
    draw(shape, state.fill, true);
}

void ComputeColorCanvas::stroke(const Path& path,
                                const StrokeStyle& style,
                                const Transform& transform)
{
    auto shape = [&](const ComputeCanvas::Paint& how,
                     const std::optional<PixelBox>& shadowedClip,
                     const ShadowShift& shift)
    { canvas.drawStroke(path, style, transform, how, shadowedClip, shift); };
    draw(shape, state.stroke, false);
}

void ComputeColorCanvas::fillGlyph(const Path& outline,
                                   const GlyphStyle& style,
                                   Point pen)
{
    auto inked = style;
    inked.smoothingLevel =
        smoothingLevelOf(state.fill.red, state.fill.green, state.fill.blue);
    auto shape = [&](const ComputeCanvas::Paint& how,
                     const std::optional<PixelBox>&,
                     const ShadowShift&)
    { canvas.drawGlyph(outline, inked, pen, how); };
    draw(shape, state.fill, false);
}

namespace
{
bool isPlainTexture(const GPU::Texture& texture, GPU::TextureFormat format)
{
    return texture.isValid() && texture.kind() == GPU::TextureType::TwoD
           && texture.format() == format;
}

bool isColourTexture(const GPU::Texture& texture)
{
    return isPlainTexture(texture, GPU::TextureFormat::RGBA8Unorm)
           || isPlainTexture(texture, GPU::TextureFormat::BGRA8Unorm);
}
} // namespace

bool ComputeColorCanvas::drawTexels(const GPU::Texture& texture,
                                    const Vector<MaskPlacement>& texels)
{
    if (!canvas.engine->readsTextures() || !isColourTexture(texture))
        return false;

    auto shape = [&](const ComputeCanvas::Paint& how,
                     const std::optional<PixelBox>&,
                     const ShadowShift&)
    { canvas.drawTexels(texture, texels, how); };
    draw(shape, {.red = 1.0, .green = 1.0, .blue = 1.0}, false);
    return true;
}

namespace
{
bool showsAnything(const SampledImage& image)
{
    auto isFiniteValue = [](float value) { return std::isfinite(value); };
    const auto& [source, destination, tint, mix, texelAlpha, transform, isSmooth] =
        image;

    return isFinite(source) && isFinite(destination) && isFinite(transform)
           && std::all_of(tint.begin(), tint.end(), isFiniteValue)
           && std::all_of(mix.begin(), mix.end(), isFiniteValue)
           && destination.width > 0.0 && destination.height > 0.0 && tint[3] > 0.f;
}

// Where the image shows whole straight texels as they are, each on a pixel of its own.
std::optional<MaskPlacement> wholeTexels(const SampledImage& image,
                                         const GPU::Texture& texture)
{
    constexpr auto farthest = 1e9;
    constexpr auto unchanged = Array<float, 4> {1.f, 1.f, 1.f, 1.f};
    const auto& [source, destination, tint, mix, texelAlpha, transform, isSmooth] =
        image;

    auto isWhole = [](double value)
    { return std::abs(value) <= farthest && value == std::floor(value); };
    auto isWithin = [](double start, double length, int size)
    { return start >= 0.0 && start + length <= size; };

    auto isWholeSized = source.width == destination.width
                        && source.height == destination.height
                        && isWhole(source.width) && isWhole(source.height);
    auto isOnPixels = isWhole(source.x) && isWhole(source.y)
                      && isWhole(destination.x) && isWhole(destination.y);
    auto isWithinTexture = isWithin(source.x, source.width, texture.width())
                           && isWithin(source.y, source.height, texture.height());

    if (texelAlpha != TexelAlpha::straight || !isWholeSized || !isOnPixels
        || !isWithinTexture || tint != unchanged || mix[3] > 0.f)
        return std::nullopt;

    return MaskPlacement {(int) source.x,
                          (int) source.y,
                          (int) source.width,
                          (int) source.height,
                          (int) destination.x,
                          (int) destination.y};
}
} // namespace

bool ComputeColorCanvas::drawSampled(const GPU::Texture& texture,
                                     const SampledImage& image)
{
    if (!canvas.engine->readsTextures() || !isColourTexture(texture))
        return false;

    if (!showsAnything(image))
        return true;

    constexpr auto white = Ink {.red = 1.0, .green = 1.0, .blue = 1.0, .alpha = 1.0};
    auto quad = quadOf(image);

    if (!isUpright(quad))
    {
        auto shape = [&](const ComputeCanvas::Paint& how,
                         const std::optional<PixelBox>&,
                         const ShadowShift&)
        { canvas.drawSampledQuad(texture, image, quad, how); };

        if (hasFiniteCorners(quad))
            draw(shape, white, false);

        return true;
    }

    auto upright = uprightImage(image, quad);

    if (!showsAnything(upright))
        return true;

    if (auto texels = wholeTexels(upright, texture))
        return drawTexels(texture, {*texels});

    auto shape = [&](const ComputeCanvas::Paint& how,
                     const std::optional<PixelBox>&,
                     const ShadowShift&)
    { canvas.drawSampled(texture, upright, how); };
    draw(shape, white, false);
    return true;
}

bool ComputeColorCanvas::fillMasks(const GPU::Texture& texture,
                                   const Vector<MaskPlacement>& masks)
{
    if (!canvas.engine->readsTextures()
        || !isPlainTexture(texture, GPU::TextureFormat::R8Unorm))
        return false;

    auto shape = [&](const ComputeCanvas::Paint& how,
                     const std::optional<PixelBox>&,
                     const ShadowShift&) { canvas.drawMasks(texture, masks, how); };
    draw(shape, state.fill, false);
    return true;
}

GradientPaint ComputeColorCanvas::gradientPaint() const
{
    const auto* shadow = castsShadow() ? &*state.shadow : nullptr;
    return canvas.gradientPaint(state.globalAlpha, state.mode, shadow);
}

bool ComputeColorCanvas::drawPrepared(const PreparedGradient& prepared)
{
    if (prepared.status == PreparedGradient::Status::unsupported)
        return false;

    if (prepared.status == PreparedGradient::Status::drawsNothing)
        return true;

    if (auto shadowInk = imageShadowInk(); shadowInk && prepared.caster)
        canvas.castGradient(*prepared.caster, *state.shadow, *shadowInk);

    canvas.drawGradient(prepared.draw);
    return true;
}

bool ComputeColorCanvas::drawLinearGradient(const Vector<GradientStop>& stops,
                                            Point start,
                                            Point end,
                                            GradientExtent extent,
                                            const Transform& transform)
{
    auto place = canvas.getPlace();

    if (place.isEmpty())
        return true;

    return drawPrepared(prepareLinearGradient(stops,
                                              start,
                                              end,
                                              extent,
                                              place.toBitmap().after(transform),
                                              gradientPaint(),
                                              place.width(),
                                              place.height()));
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

    return drawPrepared(prepareRadialGradient(stops,
                                              startCentre,
                                              startRadius,
                                              endCentre,
                                              endRadius,
                                              extent,
                                              place.toBitmap().after(transform),
                                              gradientPaint(),
                                              place.width(),
                                              place.height()));
}

void ComputeColorCanvas::setInterpolation(Canvas::Interpolation quality)
{
    state.interpolation = quality;
}

bool ComputeColorCanvas::drawImage(const ImageView& image,
                                   const Rect& destination,
                                   const Transform& transform)
{
    if (auto upright = uprightRect(destination, transform))
        return drawUprightImage(image, *upright);

    return drawTransformedImage(image, destination, transform);
}

template <typename CasterWithin>
void ComputeColorCanvas::castImageShadow(const CasterWithin& casterWithin)
{
    auto clipBox = canvas.clipPixelBox();
    auto shadowInk = imageShadowInk();

    if (!clipBox || !shadowInk)
        return;

    auto caster = casterWithin(shadowedShapeBox(*clipBox, *state.shadow));

    if (pixelCountOf(caster.getPixelBox()) > ComputeCanvas::largestPixels)
        caster = casterWithin(*clipBox);

    const auto& box = caster.getPixelBox();

    if (box != PixelBox {})
        canvas.castMask(
            caster.getAlpha(state.interpolation), box, *state.shadow, *shadowInk);
}

bool ComputeColorCanvas::drawUprightImage(const ImageView& image, const Rect& rect)
{
    auto place = canvas.getPlace();
    auto fromTop = place.fromTop(rect);

    if (!ImageSampler::canSample(image, fromTop))
        return false;

    if (!fitsImageLimits(image,
                         fromTop,
                         rect.y,
                         state.interpolation,
                         place.width(),
                         place.height()))
        return false;

    if (auto clipBox = canvas.clipPixelBox())
    {
        auto grown =
            castsShadow() ? shadowedShapeBox(*clipBox, *state.shadow) : *clipBox;
        auto casterWithin = [&](const PixelBox& area)
        { return ImageCaster {image, rect, canvas.height, area, grown}; };
        castImageShadow(casterWithin);

        auto sampler = ImageSampler {image,
                                     fromTop,
                                     rect.y,
                                     state.interpolation,
                                     place.toBitmap(*clipBox),
                                     place.toBitmap(grown)};
        canvas.drawImage(sampler, sampler.isWhole(), state.globalAlpha, state.mode);
    }

    return true;
}

bool ComputeColorCanvas::drawTransformedImage(const ImageView& image,
                                              const Rect& destination,
                                              const Transform& transform)
{
    auto place = canvas.getPlace();
    auto toBitmap = place.fromTop().after(transform);

    if (!TransformedImageGrid::canSample(image, destination, toBitmap))
        return false;

    auto bitmap = PixelBox {0, 0, place.width(), place.height()};
    auto samples = TransformedImageGrid::rowsOf(
        image, destination, toBitmap, state.interpolation);
    auto pixelBox = TransformedImageGrid::pixelBoxOf(destination, toBitmap, bitmap);

    if (!fitsImageLimits(image, samples, pixelBox))
        return false;

    if (auto clipBox = canvas.clipPixelBox())
    {
        auto casterWithin = [&](const PixelBox& area)
        {
            return TransformedImageCaster {
                image, destination, transform, canvas.height, area};
        };
        castImageShadow(casterWithin);

        auto grid = TransformedImageGrid {image,
                                          destination,
                                          toBitmap,
                                          state.interpolation,
                                          place.toBitmap(*clipBox)};
        canvas.drawImage(grid, false, state.globalAlpha, state.mode);
    }

    return true;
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
    if (!isFinite(rect))
    {
        openLayer({});
        return;
    }

    auto area = layerArea();
    auto isGrown = castsShadow() && area != canvas.clipPixelBox();

    if (!isGrown || area == PixelBox {})
    {
        openLayer(intersectBoxes(wholePixelsOf(rect, area, canvas.height), area));
        return;
    }

    auto reach = shadowedShapeBox(area, *state.shadow);
    auto whole = wholePixelsOf(rect, reach, canvas.height);
    openLayer(intersectBoxes(shadowedShapeBox(whole, *state.shadow), area));
}

PixelBox ComputeColorCanvas::layerArea() const
{
    auto clipBox = canvas.clipPixelBox();

    if (!clipBox)
        return {};

    if (!castsShadow())
        return *clipBox;

    auto grown = shadowedShapeBox(*clipBox, *state.shadow);
    auto frame = boxAround(canvas.targetFrame(), grown);
    return pixelCountOf(frame) <= ComputeCanvas::largestPixels ? grown : *clipBox;
}

void ComputeColorCanvas::openLayer(const PixelBox& box)
{
    savedStates.add(state);
    canvas.openLayer(box);
    state.globalAlpha = 1.0;
    state.mode = BlendMode::normal;
    state.shadow.reset();
}

void ComputeColorCanvas::endLayer()
{
    restore();

    if (canvas.layers.empty())
        return;

    canvas.landLayer(state.globalAlpha,
                     state.mode,
                     state.shadow.value_or(Shadow {}),
                     imageShadowInk());
}

// The ink of a layer's, gradient's or image's shadow, where one shows.
std::optional<ComputeCanvas::Paint> ComputeColorCanvas::imageShadowInk() const
{
    if (!castsShadow() || !isVisible(*state.shadow, state.globalAlpha))
        return std::nullopt;

    const auto& shadow = *state.shadow;
    return paint({shadow.red, shadow.green, shadow.blue, shadow.alpha});
}

void ComputeColorCanvas::flush() const
{
    canvas.flush();
    canvas.engine->finish();
}

void ComputeColorCanvas::drawInto(GPU::Frame& frame, int sampleCount) const
{
    if (!canvas.batch->paints.empty())
    {
        auto pause = GPU::Frame::Pause {frame};
        canvas.flush();
    }

    auto& engine = *canvas.engine;
    engine.display.draw(
        frame, engine.targetBuffer(), canvas.width, canvas.height, sampleCount);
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
