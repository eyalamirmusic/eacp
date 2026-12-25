#pragma once

#include "Color.h"

#include <array>

namespace eacp::Canvas
{
// Someone else's sRGB pixels: 8-bit RGBA with straight alpha, the top row first,
// each row starting `bytesPerRow` after the one above. They must outlive the call.
struct ImageView
{
    const std::uint8_t* pixels = nullptr;
    int width = 0;
    int height = 0;
    int bytesPerRow = 0;
};

bool hasPixels(const ImageView& image);
Rgba8 premultipliedPixel(const ImageView& image, int column, int row);

// CGInterpolationQuality's levels; standard is kCGInterpolationDefault.
enum class Interpolation
{
    standard,
    none,
    low,
    medium,
    high
};

// How many samples an axis of `samples` drawn over `size` pixels is averaged down to
// before it is sampled: `samples` itself unless medium or high reduces it.
int reducedSampleCount(int samples, double size, Interpolation quality);

// The samples averaged into one reduced sample, `weights[firstWeight]` for the first.
struct SampleSpan
{
    int first = 0;
    int count = 0;
    int firstWeight = 0;
};

// The weights, in 16384ths, that average an axis down to fewer samples.
class AxisReduction
{
public:
    AxisReduction() = default;

    // For the reduced samples from range[0] to before range[1].
    AxisReduction(int samplesToUse,
                  int reducedSamplesToUse,
                  Interpolation quality,
                  const std::array<int, 2>& range);

    bool isActive() const { return !spans.empty(); }
    const SampleSpan& spanOf(int reducedSample) const;
    const std::int16_t* weightsOf(const SampleSpan& span) const;

    // The samples that any span reads, from the first to one past the last.
    std::array<int, 2> samplesRead() const;
    int largestSpan() const;

    // One for each reduced sample of the range.
    const Vector<SampleSpan>& getSpans() const { return spans; }
    const Vector<std::int16_t>& getWeights() const { return weights; }

private:
    void addBox(int reducedSample);
    void addLanczos(double centre, double step, double inverse);
    void addSpan(int firstTap);

    int samples = 0;
    int reducedSamples = 0;
    int firstReduced = 0;
    Vector<SampleSpan> spans;
    Vector<std::int16_t> weights;
    Vector<double> kernel;
    Vector<int> taps;
};

// The premultiplied rows of an image, reduced as medium or high does for a
// destination of `width` by `height` pixels.
class ImageRows
{
public:
    ImageRows(const ImageView& imageToUse,
              double width,
              double height,
              Interpolation qualityToUse);

    int getWidth() const { return reducedWidth; }
    int getHeight() const { return reducedHeight; }

    bool isReduced() const
    {
        return reducedWidth != image.width || reducedHeight != image.height;
    }

    // Before `read`: the columns and rows it is called for.
    void select(const std::array<int, 2>& columnsToRead,
                const std::array<int, 2>& rowsToRead);

    // The selected columns of a row.
    void read(int row, Vector<Rgba8>& target);

    // What `read` averages the selected columns and rows from, columns first: each
    // axis inactive unless reduced, and the source's columns and rows.
    const AxisReduction& getAcross() const { return across; }
    const AxisReduction& getDown() const { return down; }
    const std::array<int, 2>& getSourceColumns() const { return sourceColumns; }
    const std::array<int, 2>& getSourceRows() const { return sourceRows; }

    // Whether `read` raises alpha to the largest colour.
    bool raisesAlpha() const
    {
        return quality == Interpolation::high && isReduced();
    }

    // The straight RGBA bytes of a source row, from the first source column on.
    const std::uint8_t* getSourcePixels(int row) const;

private:
    void premultiplySource(int row, Rgba8* target) const;
    void readAcross(int row, Rgba8* target);
    const Rgba8* heldRow(int row);
    void averageDown(int row, Vector<Rgba8>& target);

    ImageView image;
    Interpolation quality = Interpolation::standard;
    int reducedWidth = 0;
    int reducedHeight = 0;
    std::array<int, 2> columns = {};
    std::array<int, 2> sourceColumns = {};
    std::array<int, 2> sourceRows = {};
    AxisReduction across;
    AxisReduction down;
    Vector<Rgba8> sourceRow;
    Vector<Rgba8> heldPixels;
    Vector<int> heldRows;
    Vector<int> sums;
};
} // namespace eacp::Canvas
