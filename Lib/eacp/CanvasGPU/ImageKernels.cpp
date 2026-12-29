#include "ImageKernels.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace eacp::CanvasGPU
{
using namespace GPU;

namespace
{
using AxisShares = std::array<double, ImageWords::sharesPerAxis>;

AxisShares firstInnerAndLast(const Vector<double>& shares)
{
    auto last = shares.size() - 1;
    return {shares[0], shares[std::min(1, last)], shares[last]};
}

// In order, each once.
Vector<int> samplesReadBy(const Vector<Canvas::ImageTap>& taps)
{
    auto read = Vector<int> {};
    read.reserve(taps.size() * 2);

    for (const auto& tap: taps)
    {
        read.add(tap.sample);

        if (tap.neighbour != tap.sample)
            read.add(tap.neighbour);
    }

    std::sort(read.begin(), read.end());
    read.resize((int) (std::unique(read.begin(), read.end()) - read.begin()));
    return read;
}

// An axis uploads only the samples read when these are at most one in so many. Whole
// rows are copied at once, but the columns of a sparse axis one by one.
constexpr auto sparseColumns = 2;
constexpr auto sparseRows = 1;

// The samples of an axis that an upload holds.
class UploadedAxis
{
public:
    // Every sample from range[0] to before range[1].
    explicit UploadedAxis(const std::array<int, 2>& range)
        : first(range[0])
        , count(range[1] - range[0])
    {
    }

    // At least those that the taps read, which lie in the range.
    UploadedAxis(const Vector<Canvas::ImageTap>& taps,
                 const std::array<int, 2>& range,
                 int sparseness)
        : UploadedAxis(range)
    {
        auto isEnlarged = count <= taps.size();

        if (isEnlarged)
            return;

        sparse = samplesReadBy(taps);

        if ((std::int64_t) sparse.size() * sparseness > count)
            sparse.clear();
        else
            count = sparse.size();
    }

    int size() const { return count; }
    bool isSparse() const { return !sparse.empty(); }
    int sampleAt(int index) const
    {
        return isSparse() ? sparse[index] : first + index;
    }

    std::uint32_t indexOf(int sample) const
    {
        return (std::uint32_t) (isSparse() ? sparse.lowerBoundIndex(sample)
                                           : sample - first);
    }

private:
    int first = 0;
    int count = 0;
    Vector<int> sparse;
};

void addTaps(Vector<std::uint32_t>& words,
             const Vector<Canvas::ImageTap>& taps,
             const UploadedAxis& axis)
{
    for (const auto& tap: taps)
    {
        words.add(axis.indexOf(tap.sample));
        words.add((axis.indexOf(tap.neighbour) << ImageWords::bitsOfShift)
                  | (std::uint32_t) tap.shift);
    }
}

// Canvas::mixSamples on packed pixels, all four channels at once.
UInt mixPacked(const UInt& sample, const UInt& neighbour, const UInt& shift)
{
    auto withinChannels = (255u >> shift) * 0x01010101u;
    return sample - ((sample >> shift) & withinChannels)
           + ((neighbour >> shift) & withinChannels);
}

// Canvas::neighbourAt for eight of the values of a position's top four bits of
// fraction, four bits each: the shift, and above it whether the neighbour comes after.
constexpr unsigned bitsOfShare = 4;
constexpr unsigned neighbourIsAfter = 1u << (bitsOfShare - 1u);

std::uint32_t packedNeighbourShares(int firstValue)
{
    auto packed = std::uint32_t {0};

    for (auto i = 0; i < 8; ++i)
    {
        auto share = Canvas::neighbourAt((std::int64_t) (firstValue + i) << 28);
        auto after = share.side > 0 ? neighbourIsAfter : 0u;
        packed |= ((std::uint32_t) share.shift | after) << (bitsOfShare * i);
    }

    return packed;
}

void setWide(Vector<std::uint32_t>& words, int at, std::int64_t value)
{
    words[at] = (std::uint32_t) value;
    words[at + 1] = (std::uint32_t) ((std::uint64_t) value >> 32);
}

void addAxis(Vector<std::uint32_t>& words, const Canvas::ImageStepping& stepping)
{
    using Words = TransformedImageWords;
    auto at = words.size();
    words.resize(at + Words::wordsPerAxis);
    setWide(words, at + Words::columnStep, stepping.columnStep);
    words[at + Words::samples] = (std::uint32_t) stepping.samples;
    words[at + Words::largestShift] = (std::uint32_t) stepping.largestShift;
}

std::uint32_t packedEdge(const Canvas::TransformedImageGrid& grid, int x)
{
    constexpr auto columnEndAt = TransformedImageWords::bitsOfCoverage;
    constexpr auto rowEndAt = columnEndAt + TransformedImageWords::bitsOfEnd;
    return (std::uint32_t) grid.coverageAt(x)
           | ((std::uint32_t) grid.columnEndAt(x) << columnEndAt)
           | ((std::uint32_t) grid.rowEndAt(x) << rowEndAt);
}

// The rows of the pixel box, then their edge pixels.
void addPixels(Vector<std::uint32_t>& words, Canvas::TransformedImageGrid& grid)
{
    using Words = TransformedImageWords;
    const auto& box = grid.getPixelBox();
    auto rowAt = words.size();
    words.resize(rowAt + (box.bottom - box.top) * Words::wordsPerRow);

    auto columnOf = [&](int x) { return (std::uint32_t) (x - box.left); };

    for (auto row = box.top; row < box.bottom; ++row)
    {
        grid.setRow(row);
        auto [left, right] = grid.getColumns();
        auto [fullLeft, fullRight] = grid.getFullColumns();
        words[rowAt + Words::left] = columnOf(left);
        words[rowAt + Words::fullLeft] = columnOf(fullLeft);
        words[rowAt + Words::fullRight] = columnOf(fullRight);
        words[rowAt + Words::right] = columnOf(right);
        words[rowAt + Words::edges] = (std::uint32_t) words.size();
        setWide(
            words, rowAt + Words::startAcross, grid.getColumnStepping().rowStart);
        setWide(words, rowAt + Words::startDown, grid.getRowStepping().rowStart);
        rowAt += Words::wordsPerRow;

        for (auto x = left; x < fullLeft; ++x)
            words.add(packedEdge(grid, x));

        for (auto x = fullRight; x < right; ++x)
            words.add(packedEdge(grid, x));
    }
}

// The spans and weights of a reduction take at most this many words a sample.
constexpr std::int64_t tableWordsPerSample = 10;

std::int64_t tableWordsOf(const Canvas::AxisReduction& reduction)
{
    return (std::int64_t) reduction.getSpans().size() * ReductionPass::wordsPerSpan
           + reduction.getWeights().size();
}

// The columns first, then the rows, their sources still to be set.
void addPasses(ImagePlan& plan, const Canvas::ImageRows& samples, int height)
{
    const auto& columns = samples.getSourceColumns();
    const auto& rows = samples.getSourceRows();
    auto width = (std::uint32_t) plan.samplesAcross;

    if (const auto& across = samples.getAcross(); across.isActive())
    {
        auto pass = ReductionPass {};
        pass.width = width;
        pass.count = (std::int64_t) width * (rows[1] - rows[0]);
        pass.lineStep = (std::uint32_t) (columns[1] - columns[0]);
        addReductionTables(plan.words, pass, across, columns[0]);
        plan.reducedWords = pass.count;
        plan.passes.add(pass);
    }

    if (const auto& down = samples.getDown(); down.isActive())
    {
        auto pass = ReductionPass {};
        pass.alongRows = true;
        pass.width = width;
        pass.count = (std::int64_t) width * height;
        pass.outputBase = (std::uint32_t) plan.reducedWords;
        pass.alongStep = width;
        addReductionTables(plan.words, pass, down, rows[0]);
        plan.reducedWords += pass.count;
        plan.passes.add(pass);
    }

    if (!plan.passes.empty())
        plan.passes.back().raisesAlpha = samples.raisesAlpha();
}

void addSourcePixels(Vector<std::uint32_t>& words,
                     const Canvas::ImageRows& samples,
                     const UploadedAxis& columns,
                     const UploadedAxis& rows)
{
    constexpr auto pixelBytes = (int) sizeof(std::uint32_t);
    auto firstColumn = samples.getSourceColumns()[0];
    auto width = columns.size();
    auto at = words.size();
    words.resize(at + width * rows.size());
    auto* target = words.data() + at;

    for (auto row = 0; row < rows.size(); ++row, target += width)
    {
        const auto* source = samples.getSourcePixels(rows.sampleAt(row));

        if (!columns.isSparse())
        {
            std::memcpy(target, source, (std::size_t) width * pixelBytes);
            continue;
        }

        for (auto column = 0; column < width; ++column)
        {
            auto offset = (std::ptrdiff_t) (columns.sampleAt(column) - firstColumn);
            std::memcpy(target + column, source + offset * pixelBytes, pixelBytes);
        }
    }
}

// The words of addSamples.
std::int64_t sampleWordsOf(const Canvas::ImageRows& samples)
{
    const auto& columns = samples.getSourceColumns();
    const auto& rows = samples.getSourceRows();
    return tableWordsOf(samples.getAcross()) + tableWordsOf(samples.getDown())
           + (std::int64_t) (columns[1] - columns[0]) * (rows[1] - rows[0]);
}

// The reductions and the source's samples, for taps that read those in `box`.
void addSamples(ImagePlan& plan,
                const Canvas::ImageRows& samples,
                const Canvas::PixelBox& box)
{
    plan.samplesAcross = box.right - box.left;
    addPasses(plan, samples, box.bottom - box.top);

    auto& words = plan.words;
    auto sourceAt = (std::uint32_t) words.size();

    if (plan.passes.empty())
    {
        plan.samplesBase = sourceAt;
    }
    else
    {
        plan.passes[0].sourceBase = sourceAt;
        plan.samplesBase = plan.passes.back().outputBase;
    }

    addSourcePixels(words,
                    samples,
                    UploadedAxis {samples.getSourceColumns()},
                    UploadedAxis {samples.getSourceRows()});
}

// At least the pixels uploaded for an image that is not reduced, however it is clipped.
std::int64_t mostPixelsUploaded(const Canvas::ImageSampler& sampler)
{
    const auto& box = sampler.getSampleBox();
    auto mostOf =
        [](const Vector<Canvas::ImageTap>& taps, int samples, int sparseness)
    {
        auto read = (std::int64_t) samplesReadBy(taps).size();
        return std::min((std::int64_t) samples, read * sparseness);
    };
    return mostOf(sampler.getColumnTaps(), box.right - box.left, sparseColumns)
           * mostOf(sampler.getRowTaps(), box.bottom - box.top, sparseRows);
}

// With this many words uploaded for the pixels.
bool fitsWithSamples(const Canvas::ImageView& image,
                     const Canvas::ImageRows& samples,
                     std::int64_t pixelWords)
{
    auto isNarrowed = samples.getWidth() != image.width;
    auto isLowered = samples.getHeight() != image.height;

    if ((isNarrowed && image.width > ComputeCanvas::largestWidth)
        || (isLowered && image.height > ComputeCanvas::largestWidth))
        return false;

    auto uploaded = pixelWords + (std::int64_t) image.width * image.height;
    auto reduced = std::int64_t {0};

    if (isNarrowed)
    {
        uploaded += image.width * tableWordsPerSample;
        reduced += (std::int64_t) samples.getWidth() * image.height;
    }

    if (isLowered)
    {
        uploaded += image.height * tableWordsPerSample;
        reduced += (std::int64_t) samples.getWidth() * samples.getHeight();
    }

    return std::max(uploaded, reduced) <= ComputeCanvas::largestPixels;
}
} // namespace

bool fitsImageLimits(const Canvas::ImageView& image,
                     const Canvas::Rect& rect,
                     double bottom,
                     Canvas::Interpolation quality,
                     int width,
                     int height)
{
    auto samples = Canvas::ImageRows {image, rect.width, rect.height, quality};
    auto pixelWords = ImageWords::coverages
                      + ((std::int64_t) width + height) * ImageWords::wordsPerTap;

    if (fitsWithSamples(image, samples, pixelWords))
        return true;

    if (samples.isReduced())
        return false;

    auto bitmap = Canvas::PixelBox {0, 0, width, height};
    auto sampler =
        Canvas::ImageSampler {image, rect, bottom, quality, bitmap, bitmap};
    return pixelWords + mostPixelsUploaded(sampler) <= ComputeCanvas::largestPixels;
}

bool fitsImageLimits(const Canvas::ImageView& image,
                     const Canvas::ImageRows& samples,
                     const Canvas::PixelBox& pixelBox)
{
    auto rows = (std::int64_t) (pixelBox.bottom - pixelBox.top);
    auto mostEdges = rows * (pixelBox.right - pixelBox.left);
    auto pixelWords = TransformedImageWords::axes
                      + rows * TransformedImageWords::wordsPerRow + mostEdges;
    return fitsWithSamples(image, samples, pixelWords);
}

std::int64_t ImagePlan::reductionFuel(const CoverageLimits& limits) const
{
    auto fuel = std::int64_t {0};

    for (const auto& pass: passes)
        fuel += pass.count * pass.threadCost(limits);

    return fuel;
}

void ImagePlan::moveBy(std::uint32_t uploadedWords, std::uint32_t wordsReduced)
{
    auto readsUploaded = true;

    for (auto& pass: passes)
    {
        pass.spanBase += uploadedWords;
        pass.weightBase += uploadedWords;
        pass.sourceBase += readsUploaded ? uploadedWords : wordsReduced;
        pass.outputBase += wordsReduced;
        readsUploaded = false;
    }

    samplesBase += readsUploaded ? uploadedWords : wordsReduced;
}

ImagePlan planImage(const Canvas::ImageSampler& sampler)
{
    const auto& box = sampler.getSampleBox();
    const auto& samples = sampler.getSamples();
    const auto& columnTaps = sampler.getColumnTaps();
    const auto& rowTaps = sampler.getRowTaps();
    auto isReduced = samples.isReduced();
    auto axisOf = [isReduced](const Vector<Canvas::ImageTap>& taps,
                              const std::array<int, 2>& range,
                              int sparseness)
    {
        return isReduced ? UploadedAxis {range}
                         : UploadedAxis {taps, range, sparseness};
    };
    auto columns = axisOf(columnTaps, {box.left, box.right}, sparseColumns);
    auto rows = axisOf(rowTaps, {box.top, box.bottom}, sparseRows);
    auto plan = ImagePlan {};
    auto& words = plan.words;
    auto pixelWords = ImageWords::coverages
                      + ((std::int64_t) columnTaps.size() + rowTaps.size())
                            * ImageWords::wordsPerTap;
    auto sampleWords = isReduced ? sampleWordsOf(samples)
                                 : (std::int64_t) columns.size() * rows.size();
    words.reserve((int) (pixelWords + sampleWords));

    for (auto rowShare: firstInnerAndLast(sampler.getRowShares()))
        for (auto columnShare: firstInnerAndLast(sampler.getColumnShares()))
            words.add((std::uint32_t) Canvas::imageCoverage(columnShare, rowShare));

    addTaps(words, columnTaps, columns);
    addTaps(words, rowTaps, rows);

    if (isReduced)
    {
        addSamples(plan, samples, box);
        return plan;
    }

    plan.samplesBase = (std::uint32_t) words.size();
    plan.samplesAcross = columns.size();
    addSourcePixels(words, samples, columns, rows);
    return plan;
}

ImagePlan planImage(Canvas::TransformedImageGrid& grid)
{
    const auto& pixelBox = grid.getPixelBox();
    const auto& sampleBox = grid.getSampleBox();
    const auto& samples = grid.getSamples();
    auto rows = (std::int64_t) (pixelBox.bottom - pixelBox.top);
    auto likelyEdges = 4 * (rows + pixelBox.right - pixelBox.left);
    auto plan = ImagePlan {};
    plan.isTransformed = true;

    auto& words = plan.words;
    words.reserve((int) (TransformedImageWords::axes
                         + rows * TransformedImageWords::wordsPerRow + likelyEdges
                         + sampleWordsOf(samples)));
    addAxis(words, grid.getColumnStepping());
    addAxis(words, grid.getRowStepping());
    addPixels(words, grid);
    addSamples(plan, samples, sampleBox);
    plan.samplesBase -=
        (std::uint32_t) sampleBox.top * (std::uint32_t) plan.samplesAcross
        + (std::uint32_t) sampleBox.left;
    return plan;
}

void addUnscaledImageWords(Vector<std::uint32_t>& words, int width, int height)
{
    constexpr auto wholePixel = 255u;

    for (auto i = 0; i < ImageWords::coverages; ++i)
        words.add(wholePixel);

    for (auto samples: {width, height})
    {
        for (auto i = 0u; i < (unsigned) samples; ++i)
        {
            words.add(i);
            words.add(i << ImageWords::bitsOfShift);
        }
    }
}

UInt ImageKernelBase::sampledColour(const Tap& column, const Tap& row)
{
    auto sampleAt = [&](const UInt& sampleColumn, const UInt& sampleRow)
    {
        auto sample =
            var(samples[samplesBase + sampleRow * samplesAcross + sampleColumn]);
        auto premultiply = [&] { sample = premultiplied(sample.get()); };
        ifThen(samplesAreStraight != 0u, premultiply);
        return sample.get();
    };

    auto mixedRowsAt = [&](const UInt& sampleColumn)
    {
        auto sample = var(sampleAt(sampleColumn, row.sample));
        auto neighbour = var(sampleAt(sampleColumn, row.neighbour));
        return mixPacked(sample.get(), neighbour.get(), row.shift);
    };

    auto colour = var(sampleAt(column.sample, row.sample));
    auto mixNeighbours = [&]
    {
        auto sample = var(mixedRowsAt(column.sample));
        auto neighbour = var(mixedRowsAt(column.neighbour));
        colour = mixPacked(sample.get(), neighbour.get(), column.shift);
    };
    ifThen((column.shift | row.shift) != 0u, mixNeighbours);
    return colour.get();
}

void ImageKernelBase::definePixel(
    const PixelSource& source, const std::function<UInt(const Pixels& pixels)>& land)
{
    auto thread = var(threadId() + firstPixel);
    auto index = var(select(thread.get() < pixelCount, thread.get(), firstPixel));

    auto drawPixel = [&]
    {
        auto x = var(rectLeft + index.get() % rectWidth);
        auto y = var(rectTop + index.get() / rectWidth);
        auto column = var(x.get() - imageLeft);
        auto row = var(y.get() - imageTop);
        auto pixel = source(column.get(), row.get());
        auto clipAt =
            var(select(clipped != 0u, clipBase + y.get() * clipWidth + x.get(), 0u));
        auto throughClip = var(select(clipped != 0u, clip[clipAt.get()], 255u));
        auto coverage = var(pixel.coverage * throughClip.get() / 255u);

        auto blendOver = [&]
        {
            auto colour = var(pixel.colour());
            auto at = var(targetBase + y.get() * targetWidth + x.get());
            auto destination = var(target[at.get()]);
            write(target,
                  at.get(),
                  land({destination.get(), colour.get(), coverage.get(), blend}));
        };
        ifThen(coverage.get() != 0u, blendOver);
    };
    ifThen(thread.get() < pixelCount, drawPixel);
}

ImageKernelBase::Tap UprightImageKernelBase::tapAt(const UInt& word)
{
    constexpr auto shiftMask = (1u << ImageWords::bitsOfShift) - 1u;
    auto sample = var(image[word]);
    auto mixed = var(image[word + 1u]);
    return {sample.get(),
            mixed.get() >> ImageWords::bitsOfShift,
            mixed.get() & shiftMask};
}

ImageKernelBase::PixelSource UprightImageKernelBase::defineSource()
{
    return [this](const UInt& column, const UInt& row) -> SampledPixel
    {
        auto shareOf = [](const UInt& position, const UInt& count)
        {
            auto innerOrLast = select(position + 1u == count, 2u, 1u);
            return select(position == 0u, 0u, innerOrLast);
        };
        auto share =
            var(shareOf(row, imageHeight) * (unsigned) ImageWords::sharesPerAxis
                + shareOf(column, imageWidth));
        auto colour = [this, column, row]
        {
            auto columnsAt = var(imageBase + (unsigned) ImageWords::coverages);
            auto tapWords = (unsigned) ImageWords::wordsPerTap;
            auto rowsAt = var(columnsAt.get() + imageWidth * tapWords);
            auto columnTap = tapAt(columnsAt.get() + column * tapWords);
            auto rowTap = tapAt(rowsAt.get() + row * tapWords);
            return sampledColour(columnTap, rowTap);
        };
        return {image[imageBase + share.get()], colour};
    };
}

ImageKernelBase::Tap TransformedImageKernelBase::tapAt(const UInt2& position,
                                                       const UInt& sampleCount,
                                                       const UInt& largestShift,
                                                       const UInt& end)
{
    auto valueOf = [&](unsigned value) { return unsignedInteger(value); };
    auto last = var(toInt(sampleCount) - 1);
    auto within = [&](const Int& sample)
    { return toUInt(min(max(sample, 0), last.get())); };

    auto fraction = var(position.x() >> 28u);
    auto shares = select(fraction.get() < 8u,
                         valueOf(packedNeighbourShares(0)),
                         valueOf(packedNeighbourShares(8)));
    auto share = var(shares >> ((fraction.get() & 7u) * bitsOfShare));
    auto found = var(share.get() & (neighbourIsAfter - 1u));
    auto isMixed = end == (unsigned) Canvas::ImageEnd::none
                   && found.get() <= largestShift && found.get() != 0u;
    auto shift = var(select(isMixed, found.get(), 0u));

    // One sample beyond the ends at most, so that a step to the neighbour never wraps.
    auto whole = var(min(max(toInt(position.y()), -1), toInt(sampleCount)));
    auto side = select((share.get() & neighbourIsAfter) != 0u, 1, -1);
    auto endSample = select(
        end == (unsigned) Canvas::ImageEnd::first, valueOf(0u), toUInt(last.get()));
    auto sample = var(select(
        end == (unsigned) Canvas::ImageEnd::none, within(whole.get()), endSample));
    auto neighbour =
        var(select(shift.get() != 0u, within(whole.get() + side), sample.get()));
    return {sample.get(), neighbour.get(), shift.get()};
}

ImageKernelBase::PixelSource TransformedImageKernelBase::defineSource()
{
    using Words = TransformedImageWords;
    auto wide = defineWideArithmetic();

    return [this, wide](const UInt& column, const UInt& row) -> SampledPixel
    {
        auto firstRowWord = var(imageBase + (unsigned) Words::axes
                                + row * (unsigned) Words::wordsPerRow);
        auto rowWord = [this, rowAt = firstRowWord.get()](int word)
        { return image[rowAt + (unsigned) word]; };
        auto left = var(rowWord(Words::left));
        auto fullLeft = var(rowWord(Words::fullLeft));
        auto fullRight = var(rowWord(Words::fullRight));
        auto right = var(rowWord(Words::right));

        auto isBeforeFull = column < fullLeft.get();
        auto isAfterFull = column >= fullRight.get();
        auto isEdge = var(column >= left.get() && column < right.get()
                          && (isBeforeFull || isAfterFull));
        auto skipped = select(
            isBeforeFull, left.get(), left.get() + fullRight.get() - fullLeft.get());
        auto edgeAt =
            var(select(isEdge.get(),
                       imageBase + rowWord(Words::edges) + column - skipped,
                       imageBase));
        auto isFull = column >= fullLeft.get() && column < fullRight.get();
        auto whole = select(isFull, 255u, 0u);
        auto packed = var(select(isEdge.get(), image[edgeAt.get()], whole));

        auto colour = [this, wide, rowWord, column, edge = packed.get()]
        {
            auto tapOf = [&](int axis, int start, unsigned endAt)
            {
                auto axisWord = [&](int word)
                {
                    auto at = axis * Words::wordsPerAxis + word;
                    return image[imageBase + (unsigned) at];
                };
                auto step = uint2(axisWord(Words::columnStep),
                                  axisWord(Words::columnStep + 1));
                auto rowStart = uint2(rowWord(start), rowWord(start + 1));
                auto position =
                    var(wide.add64(rowStart, wide.multiplyBy(step, column)));
                auto sampleCount = var(axisWord(Words::samples));
                auto largestShift = var(axisWord(Words::largestShift));
                auto end = var((edge >> endAt) & ((1u << Words::bitsOfEnd) - 1u));
                return tapAt(position.get(),
                             sampleCount.get(),
                             largestShift.get(),
                             end.get());
            };
            constexpr auto columnEndAt = Words::bitsOfCoverage;
            constexpr auto rowEndAt = columnEndAt + Words::bitsOfEnd;
            auto columnTap = tapOf(0, Words::startAcross, columnEndAt);
            auto rowTap = tapOf(1, Words::startDown, rowEndAt);
            return sampledColour(columnTap, rowTap);
        };
        return {packed.get() & ((1u << Words::bitsOfCoverage) - 1u), colour};
    };
}

ImageKernel::ImageKernel()
{
    compile();
}

void ImageKernel::define()
{
    auto land = [&](const Pixels& pixels)
    { return basicShadingBlend(pixels, alpha); };
    definePixel(defineSource(), land);
}

AdvancedImageKernel::AdvancedImageKernel()
{
    compile();
}

void AdvancedImageKernel::define()
{
    auto land = [&](const Pixels& pixels)
    { return advancedLanding(pixels, alpha, byLayerRule); };
    definePixel(defineSource(), land);
}

TransformedImageKernel::TransformedImageKernel()
{
    compile();
}

void TransformedImageKernel::define()
{
    auto land = [&](const Pixels& pixels)
    { return basicShadingBlend(pixels, alpha); };
    definePixel(defineSource(), land);
}

AdvancedTransformedImageKernel::AdvancedTransformedImageKernel()
{
    compile();
}

void AdvancedTransformedImageKernel::define()
{
    auto land = [&](const Pixels& pixels)
    { return advancedShadingBlend(pixels, alpha); };
    definePixel(defineSource(), land);
}
} // namespace eacp::CanvasGPU
