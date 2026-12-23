#include "ComputeCanvas.h"
#include "CoverageKernels.h"

#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <span>

namespace eacp::CanvasGPU
{
using namespace Canvas;

namespace
{
// One fill's pieces as the coverage kernel reads them.
struct PieceTable
{
    Vector<std::int32_t> pieces;
    Vector<std::uint32_t> rows;
    std::int64_t scratchWords = 0;
};

PieceTable tabulate(const EdgePieces& edges)
{
    auto table = PieceTable {};

    for (auto row = 0; row < edges.height; ++row)
    {
        const auto& rowPieces = edges.rows[row];
        table.rows.add((std::uint32_t) (table.pieces.size() / 4));
        table.rows.add((std::uint32_t) rowPieces.size());
        table.rows.add((std::uint32_t) table.scratchWords);
        table.rows.add(0u);

        for (const auto& piece: rowPieces)
            for (auto value: {piece.x0, piece.y0, piece.x1, piece.y1})
                table.pieces.add((std::int32_t) value);

        table.scratchWords += coverageScratchWords(rowPieces.size(), edges.width);
    }

    return table;
}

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
} // namespace

struct ComputeCanvas::Engine
{
    virtual ~Engine() = default;

    virtual void coverPieces(const PieceTable& table, FillRule rule) = 0;
    virtual void setCoverage(const Vector<std::uint32_t>& coverage) = 0;
    virtual void paint(unsigned mode, bool hasClip) = 0;
    virtual Vector<std::uint32_t> readClip() = 0;
    virtual void writeClip(const Vector<std::uint32_t>& words) = 0;
    virtual Vector<std::uint32_t> readTarget() = 0;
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

    void coverPieces(const PieceTable& table, FillRule rule) override
    {
        scratch.clear();
        scratch.resize((int) table.scratchWords, 0);

        auto bindings = GPU::CpuCompute::Bindings {};
        bindings.set(coverageKernel.pieces, constSpanOf(table.pieces));
        bindings.set(coverageKernel.rows, constSpanOf(table.rows));
        bindings.set(coverageKernel.scratch, spanOf(scratch));
        bindings.set(coverageKernel.coverage, spanOf(coverage));
        coverageKernel.width = (unsigned) width;
        coverageKernel.height = (unsigned) height;
        coverageKernel.evenOdd = rule == FillRule::evenOdd ? 1u : 0u;
        coverageExecutor.dispatch(bindings, height);
    }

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
        paintExecutor.dispatch(bindings, width * height);
    }

    Vector<std::uint32_t> readClip() override { return clip; }
    void writeClip(const Vector<std::uint32_t>& words) override { clip = words; }
    Vector<std::uint32_t> readTarget() override { return target; }

private:
    int width;
    int height;
    CoverageKernel coverageKernel;
    PaintKernel paintKernel;
    GPU::CpuCompute::Executor coverageExecutor {coverageKernel};
    GPU::CpuCompute::Executor paintExecutor {paintKernel};
    Vector<std::int32_t> scratch;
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
    {
        auto zeros = Vector<std::uint32_t> {};
        zeros.resize(std::max(width * height, 1), 0u);
        coverage.update(zeros.data(), pixelBytes);
        clip.update(zeros.data(), pixelBytes);
        target.update(zeros.data(), pixelBytes);
        coverageKernel.prepare(device);
        paintKernel.prepare(device);
    }

    void coverPieces(const PieceTable& table, FillRule rule) override
    {
        auto pieces = bufferOf(table.pieces);
        auto rows = bufferOf(table.rows);
        auto scratch =
            device.makeBuffer(4 * std::max(table.scratchWords, std::int64_t {1}));

        coverageKernel.pieces = pieces;
        coverageKernel.rows = rows;
        coverageKernel.scratch = scratch;
        coverageKernel.coverage = coverage;
        coverageKernel.width = (unsigned) width;
        coverageKernel.height = (unsigned) height;
        coverageKernel.evenOdd = rule == FillRule::evenOdd ? 1u : 0u;
        run(coverageKernel, height);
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
        run(paintKernel, width * height);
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

    void run(GPU::ComputeProgram& program, int count)
    {
        if (count == 0)
            return;

        auto commands = device.makeCommandBuffer();

        {
            auto pass = commands.beginCompute();
            pass.dispatch(program, count);
        }

        commands.commit();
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
    CoverageKernel coverageKernel;
    PaintKernel paintKernel;
};

std::unique_ptr<ComputeCanvas::Engine>
    makeEngine(int width, int height, Backend backend)
{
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
} // namespace

ComputeCanvas::ComputeCanvas(int widthToUse, int heightToUse, Backend backend)
    : width(widthToUse)
    , height(heightToUse)
    , engine(makeEngine(widthToUse, heightToUse, backend))
{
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

void ComputeCanvas::coverPath(const Path& path, FillRule rule)
{
    auto polygons = flatten(path);

    if (!hasCurves(path))
        if (auto box = findAxisAlignedBox(polygons))
        {
            engine->setCoverage(widen(rasterizeBox(*box, width, height)));
            return;
        }

    engine->coverPieces(tabulate(buildEdgePieces(polygons, width, height)), rule);
}

void ComputeCanvas::cover(const Vector<Polygon>& polygons, FillRule rule)
{
    engine->coverPieces(tabulate(buildEdgePieces(polygons, width, height)), rule);
}

void ComputeCanvas::paint()
{
    engine->paint(PaintKernel::paintMode, hasClip);
}

void ComputeCanvas::fill(const Path& path, FillRule rule)
{
    coverPath(path, rule);
    paint();
}

void ComputeCanvas::fillRect(const Rect& rect)
{
    engine->setCoverage(widen(rasterizeFillRect(rect, width, height)));
    paint();
}

void ComputeCanvas::fillGlyph(const Path& outline,
                              const GlyphStyle& style,
                              Point pen)
{
    auto contours = flattenGlyph(outline, style, glyphOrigin(pen, style.size));

    if (style.smoothing)
        contours =
            smoothGlyph(contours, smoothingOutset(style.size, style.smoothingLevel));

    cover(contours, FillRule::nonZero);
    paint();
}

void ComputeCanvas::clip(const Path& path, FillRule rule)
{
    coverPath(path, rule);
    engine->paint(hasClip ? PaintKernel::clipMode : PaintKernel::setClipMode,
                  hasClip);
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
