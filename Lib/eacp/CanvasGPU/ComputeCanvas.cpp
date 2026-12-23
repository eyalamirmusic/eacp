#include "ComputeCanvas.h"
#include "CoverageKernels.h"

#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <span>
#include <stdexcept>

namespace eacp::CanvasGPU
{
using namespace Canvas;

namespace
{
// The rows of one group as the coverage kernel reads them: per slot (first
// piece, piece count, scratch offset, pixel row).
struct RowGroup
{
    Vector<std::int32_t> pieces;
    Vector<std::uint32_t> rows;
    std::int64_t scratchWords = 0;
    Vector<int> pixelRows;
    Vector<std::int64_t> crossings;
    Vector<std::int32_t> order;
};

Vector<std::uint32_t> widen(const Mask& mask)
{
    auto words = Vector<std::uint32_t> {};

    for (auto value: mask.pixels)
        words.add(value);

    return words;
}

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

double secondsSince(std::chrono::steady_clock::time_point started)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - started)
        .count();
}

void require(bool condition, const char* what)
{
    if (!condition)
        throw std::logic_error(what);
}
} // namespace

struct ComputeCanvas::Engine
{
    virtual ~Engine() = default;

    virtual void beginCover(const RowGroup& group, FillRule rule) = 0;

    // One submission of the coverage kernel; its seconds, commit to completion.
    virtual double dispatchCover(const Vector<std::uint32_t>& items) = 0;
    virtual Vector<std::int32_t> readState() = 0;

    virtual void setCoverage(const Vector<std::uint32_t>& coverage) = 0;
    virtual void paint(unsigned mode, bool hasClip) = 0;
    virtual Vector<std::uint32_t> readClip() = 0;
    virtual void writeClip(const Vector<std::uint32_t>& words) = 0;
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
        coverage.resize(width * height, 0u);
        clip.resize(width * height, 0u);
        target.resize(width * height, 0u);
    }

    void beginCover(const RowGroup& groupToUse, FillRule rule) override
    {
        group = &groupToUse;
        scratch.clear();
        scratch.resize((int) std::max(group->scratchWords, std::int64_t {1}), 0);
        state.clear();
        state.resize(std::max(group->pixelRows.size(), 1) * coverageStateWords, 0);
        coverageKernel.width = (unsigned) width;
        coverageKernel.height = (unsigned) height;
        coverageKernel.evenOdd = rule == FillRule::evenOdd ? 1u : 0u;
    }

    double dispatchCover(const Vector<std::uint32_t>& items) override
    {
        auto started = std::chrono::steady_clock::now();
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(coverageKernel.pieces, constSpanOf(group->pieces));
        bindings.set(coverageKernel.rows, constSpanOf(group->rows));
        bindings.set(coverageKernel.items, constSpanOf(items));
        bindings.set(coverageKernel.state, spanOf(state));
        bindings.set(coverageKernel.scratch, spanOf(scratch));
        bindings.set(coverageKernel.coverage, spanOf(coverage));
        coverageExecutor.dispatch(bindings, items.size() / 2);
        return secondsSince(started);
    }

    Vector<std::int32_t> readState() override { return state; }

    void setCoverage(const Vector<std::uint32_t>& words) override
    {
        coverage = words;
    }

    void paint(unsigned mode, bool hasClip) override
    {
        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(paintKernel.coverage, constSpanOf(coverage));
        bindings.set(paintKernel.clip, spanOf(clip));
        bindings.set(paintKernel.target, spanOf(target));
        paintKernel.pixelCount = (unsigned) (width * height);
        paintKernel.mode = mode;
        paintKernel.hasClip = hasClip ? 1u : 0u;

        for (auto first = 0; first < width * height;
             first += PaintKernel::paintPixels)
        {
            paintKernel.firstPixel = (unsigned) first;
            paintExecutor.dispatch(
                bindings,
                std::min(PaintKernel::paintPixels, width * height - first));
        }
    }

    Vector<std::uint32_t> readClip() override { return clip; }
    void writeClip(const Vector<std::uint32_t>& words) override { clip = words; }
    Vector<std::uint32_t> readTarget() override { return target; }

private:
    int width;
    int height;
    const RowGroup* group = nullptr;
    CoverageKernel coverageKernel;
    PaintKernel paintKernel;
    GPU::CpuCompute::Executor coverageExecutor {coverageKernel};
    GPU::CpuCompute::Executor paintExecutor {paintKernel};
    Vector<std::int32_t> scratch;
    Vector<std::int32_t> state;
    Vector<std::uint32_t> coverage;
    Vector<std::uint32_t> clip;
    Vector<std::uint32_t> target;
};

class DeviceEngine final : public ComputeCanvas::Engine
{
public:
    DeviceEngine(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
        , device(GPU::Device::shared())
        , pixelBytes(4 * std::max(width * height, 1))
        , coverage(device.makeBuffer(pixelBytes))
        , clip(device.makeBuffer(pixelBytes))
        , target(device.makeBuffer(pixelBytes))
        , pieces(device.makeBuffer(4))
        , rows(device.makeBuffer(4))
        , scratch(device.makeBuffer(4))
        , state(device.makeBuffer(4))
    {
        auto zeros = Vector<std::uint32_t> {};
        zeros.resize(std::max(width * height, 1), 0u);
        coverage.update(zeros.data(), pixelBytes);
        clip.update(zeros.data(), pixelBytes);
        target.update(zeros.data(), pixelBytes);
        coverageKernel.prepare(device);
        paintKernel.prepare(device);
    }

    void beginCover(const RowGroup& group, FillRule rule) override
    {
        slots = group.pixelRows.size();
        pieces = bufferOf(group.pieces);
        rows = bufferOf(group.rows);
        scratch =
            device.makeBuffer(4 * std::max(group.scratchWords, std::int64_t {1}));

        auto zeros = Vector<std::int32_t> {};
        zeros.resize(std::max(slots, 1) * coverageStateWords, 0);
        state = bufferOf(zeros);

        coverageKernel.pieces = pieces;
        coverageKernel.rows = rows;
        coverageKernel.state = state;
        coverageKernel.scratch = scratch;
        coverageKernel.coverage = coverage;
        coverageKernel.width = (unsigned) width;
        coverageKernel.height = (unsigned) height;
        coverageKernel.evenOdd = rule == FillRule::evenOdd ? 1u : 0u;
    }

    double dispatchCover(const Vector<std::uint32_t>& items) override
    {
        auto itemBuffer = bufferOf(items);
        coverageKernel.items = itemBuffer;

        auto started = std::chrono::steady_clock::now();
        run(coverageKernel, items.size() / 2);
        return secondsSince(started);
    }

    Vector<std::int32_t> readState() override
    {
        auto words = Vector<std::int32_t> {};
        words.resize(std::max(slots, 1) * coverageStateWords, 0);
        state.read(words.data(), 4 * words.size());
        return words;
    }

    void setCoverage(const Vector<std::uint32_t>& words) override
    {
        coverage.update(words.data(), 4 * words.size());
    }

    void paint(unsigned mode, bool hasClip) override
    {
        paintKernel.coverage = coverage;
        paintKernel.clip = clip;
        paintKernel.target = target;
        paintKernel.pixelCount = (unsigned) (width * height);
        paintKernel.mode = mode;
        paintKernel.hasClip = hasClip ? 1u : 0u;

        for (auto first = 0; first < width * height;
             first += PaintKernel::paintPixels)
        {
            paintKernel.firstPixel = (unsigned) first;
            run(paintKernel,
                std::min(PaintKernel::paintPixels, width * height - first));
        }
    }

    Vector<std::uint32_t> readClip() override { return read(clip); }

    void writeClip(const Vector<std::uint32_t>& words) override
    {
        clip.update(words.data(), 4 * words.size());
    }

    Vector<std::uint32_t> readTarget() override { return read(target); }

private:
    template <typename T>
    GPU::Buffer bufferOf(const Vector<T>& values)
    {
        if (values.empty())
            return device.makeBuffer(4);

        return device.makeBuffer(
            values.data(), 4 * values.size(), GPU::BufferUsage::Storage);
    }

    // Each call is a command buffer of its own, committed and waited for.
    void run(GPU::ComputeProgram& program, int count)
    {
        if (count == 0)
            return;

        auto commands = device.makeCommandBuffer();

        {
            auto pass = commands.beginCompute("canvas");
            pass.dispatch(program, count);
        }

        commands.commit();
        gpuSeconds += commands.timings().milliseconds / 1000;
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
    GPU::Buffer coverage;
    GPU::Buffer clip;
    GPU::Buffer target;
    GPU::Buffer pieces;
    GPU::Buffer rows;
    GPU::Buffer scratch;
    GPU::Buffer state;
    int slots = 0;
    CoverageKernel coverageKernel;
    PaintKernel paintKernel;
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

bool hasCurves(const Path& path)
{
    for (const auto& element: path.getElements())
        if (element.verb == Verb::quad || element.verb == Verb::cubic)
            return true;

    return false;
}

// Consecutive rows whose scratch fits the budget.
Vector<RowGroup> groupRows(const EdgePieces& edges, std::int64_t scratchBudget)
{
    auto groups = Vector<RowGroup> {};

    for (auto row = 0; row < edges.height; ++row)
    {
        const auto& rowPieces = edges.rows[row];
        auto crossings = coverageCrossingBound(rowPieces);
        auto words = coverageScratchWords(rowPieces.size(), crossings, edges.width);

        if (words > scratchBudget)
            throw std::length_error("eacp-canvas-gpu: a row's coverage scratch "
                                    "exceeds CoverageLimits::scratchWords");

        if (groups.empty() || groups.back().scratchWords + words > scratchBudget)
            groups.create();

        auto& group = groups.back();
        group.rows.add((std::uint32_t) (group.pieces.size() / 4));
        group.rows.add((std::uint32_t) rowPieces.size());
        group.rows.add((std::uint32_t) group.scratchWords);
        group.rows.add((std::uint32_t) row);
        group.rows.add((std::uint32_t) crossings);
        group.rows.add((std::uint32_t) group.order.size());

        for (auto word = 6; word < coverageRowWords; ++word)
            group.rows.add(0u);

        auto order = Vector<std::int32_t> {};

        for (auto k = 0; k < rowPieces.size(); ++k)
            order.add(k);

        std::stable_sort(order.begin(),
                         order.end(),
                         [&](std::int32_t a, std::int32_t b)
                         {
                             const auto& p = rowPieces[a];
                             const auto& q = rowPieces[b];
                             return std::min(p.y0, p.y1) < std::min(q.y0, q.y1);
                         });

        for (auto k: order)
            group.order.add(k);

        group.pixelRows.add(row);
        group.crossings.add(crossings);

        for (const auto& piece: rowPieces)
            for (auto value: {piece.x0, piece.y0, piece.x1, piece.y1})
                group.pieces.add((std::int32_t) value);

        group.scratchWords += words;
    }

    for (auto& group: groups)
    {
        auto orderAt = (std::uint32_t) group.pieces.size();

        for (auto k: group.order)
            group.pieces.add(k);

        for (auto slot = 0; slot < group.pixelRows.size(); ++slot)
            group.rows[slot * coverageRowWords + 5] += orderAt;
    }

    return groups;
}
} // namespace

ComputeCanvas::ComputeCanvas(int widthToUse,
                             int heightToUse,
                             Backend backend,
                             CoverageLimits limitsToUse)
    : width(widthToUse)
    , height(heightToUse)
    , limits(limitsToUse)
    , engine(makeEngine(widthToUse, heightToUse, backend))
{
    require(limits.threadFuel >= 1 && limits.threadFuel < (std::int64_t {1} << 30),
            "eacp-canvas-gpu: threadFuel out of range");
    require(limits.submissionFuel >= limits.threadFuel + CoverageCost::maxStep,
            "eacp-canvas-gpu: submissionFuel below one thread's bound");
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

// Each submission grants every unfinished row an equal share of the
// submission's fuel, at most threadFuel and never more than the row's
// remaining work bound, and holds only as many rows as the submission's bound
// allows. After it, the kernel's own count of what each row spent comes back
// and is checked against its grant and the work bound.
void ComputeCanvas::coverEdges(const EdgePieces& edges, FillRule rule)
{
    using CoverageCost::maxStep;

    auto planned = std::chrono::steady_clock::now();
    auto groups = groupRows(edges, limits.scratchWords);
    stats.planSeconds += secondsSince(planned);

    for (const auto& group: groups)
    {
        planned = std::chrono::steady_clock::now();
        auto slots = group.pixelRows.size();
        auto remaining = Vector<double> {};
        auto done = Vector<char> {};

        for (auto slot = 0; slot < slots; ++slot)
        {
            auto row = group.pixelRows[slot];
            remaining.add(coverageWorkBound(
                edges.rows[row], group.crossings[slot], edges.width));
            done.add(false);
        }

        stats.planSeconds += secondsSince(planned);
        auto uploadStarted = std::chrono::steady_clock::now();
        engine->beginCover(group, rule);
        stats.uploadSeconds += secondsSince(uploadStarted);
        auto unfinished = slots;

        while (unfinished > 0)
        {
            auto share = std::clamp(limits.submissionFuel / unfinished - maxStep,
                                    std::int64_t {1},
                                    limits.threadFuel);
            auto items = Vector<std::uint32_t> {};
            auto grants = Vector<std::int64_t> {};
            auto bound = std::int64_t {0};

            for (auto slot = 0; slot < slots; ++slot)
            {
                if (done[slot])
                    continue;

                auto grant = (std::int64_t) std::min(
                    (double) share, std::max(1.0, std::ceil(remaining[slot])));

                if (bound + grant + maxStep > limits.submissionFuel)
                    break;

                items.add((std::uint32_t) slot);
                items.add((std::uint32_t) grant);
                grants.add(grant);
                bound += grant + maxStep;
            }

            require(!grants.empty(), "eacp-canvas-gpu: a submission holds no row");
            require(bound <= limits.submissionFuel,
                    "eacp-canvas-gpu: submission bound exceeded");

            auto gpuBefore = engine->gpuSeconds;
            auto seconds = engine->dispatchCover(items);
            stats.gpuSeconds += engine->gpuSeconds - gpuBefore;
            auto readStarted = std::chrono::steady_clock::now();
            auto state = engine->readState();
            stats.readbackSeconds += secondsSince(readStarted);
            auto submissionUsed = std::int64_t {0};

            for (auto k = 0; k < grants.size(); ++k)
            {
                auto slot = (int) items[2 * k];
                auto at = slot * coverageStateWords;
                auto used = (std::int64_t) state[at + coverageUsedWord];
                auto finished = state[at + coveragePhaseWord] == coverageDone;

                require(state[at + coveragePhaseWord] != coverageOverflow,
                        "eacp-canvas-gpu: a row found more crossings than its "
                        "bound");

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

            ++stats.submissions;
            stats.largestSubmissionBound =
                std::max(stats.largestSubmissionBound, bound);
            stats.largestSubmissionUsed =
                std::max(stats.largestSubmissionUsed, submissionUsed);
            stats.coverageSeconds += seconds;

            if (seconds > stats.longestSubmission)
            {
                stats.longestSubmission = seconds;
                stats.longestSubmissionUsed = submissionUsed;
            }
        }
    }
}

void ComputeCanvas::coverPath(const Path& path, FillRule rule)
{
    auto started = std::chrono::steady_clock::now();
    auto polygons = flatten(path);

    if (!hasCurves(path))
        if (auto box = findAxisAlignedBox(polygons))
        {
            auto words = widen(rasterizeBox(*box, width, height));
            stats.edgeSeconds += secondsSince(started);
            auto uploadStarted = std::chrono::steady_clock::now();
            engine->setCoverage(words);
            stats.uploadSeconds += secondsSince(uploadStarted);
            return;
        }

    auto edges = buildEdgePieces(polygons, width, height);
    stats.edgeSeconds += secondsSince(started);
    coverEdges(edges, rule);
}

void ComputeCanvas::cover(const Vector<Polygon>& polygons, FillRule rule)
{
    auto started = std::chrono::steady_clock::now();
    auto edges = buildEdgePieces(polygons, width, height);
    stats.edgeSeconds += secondsSince(started);
    coverEdges(edges, rule);
}

void ComputeCanvas::paint()
{
    paintWith(PaintKernel::paintMode);
}

void ComputeCanvas::paintWith(unsigned mode)
{
    auto started = std::chrono::steady_clock::now();
    auto gpuBefore = engine->gpuSeconds;
    engine->paint(mode, hasClip);
    stats.gpuSeconds += engine->gpuSeconds - gpuBefore;
    stats.coverageSeconds += secondsSince(started);
    ++stats.paints;
}

void ComputeCanvas::fill(const Path& path, FillRule rule)
{
    ++stats.fills;
    coverPath(path, rule);
    paint();
}

void ComputeCanvas::fillRect(const Rect& rect)
{
    ++stats.fills;
    auto started = std::chrono::steady_clock::now();
    auto words = widen(rasterizeFillRect(rect, width, height));
    stats.edgeSeconds += secondsSince(started);
    auto uploadStarted = std::chrono::steady_clock::now();
    engine->setCoverage(words);
    stats.uploadSeconds += secondsSince(uploadStarted);
    paint();
}

void ComputeCanvas::fillGlyph(const Path& outline,
                              const GlyphStyle& style,
                              Point pen)
{
    ++stats.fills;
    auto started = std::chrono::steady_clock::now();
    auto polygons = glyphContours(outline, style, glyphOrigin(pen, style.size));
    stats.edgeSeconds += secondsSince(started);
    cover(polygons, FillRule::nonZero);
    paint();
}

void ComputeCanvas::clip(const Path& path, FillRule rule)
{
    ++stats.fills;
    coverPath(path, rule);
    paintWith(hasClip ? PaintKernel::clipMode : PaintKernel::setClipMode);
    hasClip = true;
}

void ComputeCanvas::save()
{
    if (hasClip)
        savedClips.add(engine->readClip());
    else
        savedClips.add(std::nullopt);
}

void ComputeCanvas::restore()
{
    if (savedClips.empty())
        return;

    auto saved = std::move(savedClips.back());
    savedClips.erase(savedClips.end() - 1, savedClips.end());
    hasClip = saved.has_value();

    if (saved)
        engine->writeClip(*saved);
}

Mask ComputeCanvas::getMask() const
{
    auto mask = Mask {width, height};
    auto words = engine->readTarget();

    for (auto i = 0; i < mask.pixels.size(); ++i)
        mask.pixels[i] = (std::uint8_t) words[i];

    return mask;
}
} // namespace eacp::CanvasGPU
