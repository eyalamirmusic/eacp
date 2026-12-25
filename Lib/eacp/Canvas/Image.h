#pragma once

#include "ImagePosition.h"
#include "ImageReduction.h"
#include "Mask.h"
#include "Path.h"

#include <optional>

namespace eacp::Canvas
{
// `samples` samples over `size` pixels from `start` on, in an image whose other axis
// has `otherScale` pixels a sample, which the rounding of positions depends on.
class ImageAxis
{
public:
    ImageAxis(int samplesToUse,
              double startToUse,
              double sizeToUse,
              double otherScale);

    // For the rows: `bottom` is how far the rectangle ends above the bitmap's bottom.
    void setBottom(double bottom);

    struct SampleRange
    {
        int clamped(std::int64_t sample) const;

        int first = 0;
        int end = 0;
    };

    // For the rows: leaves out those far from these pixels before sampling.
    void cropToPixels(const std::array<int, 2>& pixels)
    {
        kept = rowsKeptFor(pixels);
    }

    // All samples, or the rows left by cropToPixels.
    const SampleRange& getKept() const { return kept; }

    // Finite, with a size a float can scale to.
    bool isValid() const;

    // Unscaled, from a whole pixel on.
    bool isWhole() const;

    bool isUnscaled() const { return size == samples; }

    // The pixels it touches, from the first to one past the last, within a range.
    std::array<int, 2> pixelsWithin(int low, int high) const;

    // Whether its start cuts through the pixel.
    bool startsInside(int pixel) const;

    // Whether part of the pixel is before its start, or past its end.
    bool startsAfter(int pixel) const { return pixel < start; }
    bool endsBefore(int pixel) const;

    double getSamplesPerPixel() const { return samplesPerPixel; }

    // Of a pixel's centre from the first sample kept, in samples with 32 bits of
    // fraction.
    std::int64_t positionWithinKept(int pixel) const;

    // The share of each of the pixels drawn that the image covers.
    Vector<double> sharesOf(const std::array<int, 2>& pixels) const;

    // A tap for each of the pixels drawn, from pixels[0] to before pixels[1].
    Vector<ImageTap> tapsFor(const std::array<int, 2>& pixels,
                             Interpolation quality) const;

private:
    double getEnd() const;
    double sampleAtEdge(int pixel) const;

    // The rows of the image that the pixels are drawn from.
    SampleRange rowsKeptFor(const std::array<int, 2>& pixels) const;

    // The position is in samples, with 32 bits of fraction.
    ImageTap tapAt(int pixel, std::int64_t position, bool isNearest) const;

    int samples = 0;
    double size = 0.0;
    double wantedStart = 0.0;
    double start = 0.0;
    double scale = 0.0;
    double samplesPerPixel = 0.0;
    double firstSamplePosition = 0.0;
    SampleRange kept;
    double startError = 0.0;
};

// The axes of an image of `width` by `height` samples over a rectangle, y down.
ImageAxis columnsOf(int width, int height, const Rect& rect);
ImageAxis rowsOf(int width, int height, const Rect& rect);

struct SampledRange
{
    int first = 0;
    int last = 0;
};

// The samples that the taps read, at least one tap.
SampledRange sampledBy(const Vector<ImageTap>& taps);

// The rectangle a transform that only moves it and scales it by positive factors takes
// `rect` to, for ImageSampler; nothing for any other transform.
std::optional<Rect> uprightRect(const Rect& rect, const Transform& transform);

// The coverage of a pixel an upright image covers these shares of, across and down.
int imageCoverage(double columnShare, double rowShare);

// An image drawn over a rectangle, y down from the top of the bitmap, a row at a
// time: its premultiplied colours and how much of each pixel it covers.
class ImageSampler
{
public:
    // Whether the image and rectangle hold pixels.
    static bool canSample(const ImageView& image, const Rect& rect);

    // Whether every sample lands on a pixel of its own: unscaled and at whole pixels.
    static bool fitsPixels(const ImageView& image, const Rect& rect);

    // `bottom` is how far the rectangle ends above the bitmap's bottom. Rows far from
    // the area to keep, which holds the area, are left out before sampling.
    ImageSampler(const ImageView& imageToUse,
                 const Rect& rect,
                 double bottom,
                 Interpolation quality,
                 const PixelBox& area,
                 const PixelBox& areaToKeep);

    // The pixels of the area the image touches.
    const PixelBox& getPixelBox() const { return box; }

    // As fitsPixels.
    bool isWhole() const { return whole; }

    // At whole pixels, and reduced to exactly as many samples.
    bool isReducedToPixels() const { return reducedToPixels; }

    // Before `at` and `coverageAt` of a row in the pixel box.
    void setRow(int rowFromTop);
    std::array<int, 2> getColumns() const { return {box.left, box.right}; }
    Rgba8 at(int x) const;
    int coverageAt(int x) const;

    // For each column and row of the pixel box, unless it is empty.
    const Vector<ImageTap>& getColumnTaps() const { return columns; }
    const Vector<ImageTap>& getRowTaps() const { return rows; }
    const Vector<double>& getColumnShares() const { return columnShares; }
    const Vector<double>& getRowShares() const { return rowShares; }

    // The samples the taps read, rows from the top of the image, reduced or not.
    const PixelBox& getSampleBox() const { return sampleBox; }

    // With the sample box selected.
    const ImageRows& getSamples() const { return image; }

private:
    struct SourceRow
    {
        int row = -1;
        Vector<Rgba8> pixels;
    };

    const Vector<Rgba8>& premultiplied(int row, int rowToKeep);

    ImageRows image;
    PixelBox box;
    bool whole = false;
    bool reducedToPixels = false;
    Vector<ImageTap> columns;
    Vector<ImageTap> rows;
    Vector<double> columnShares;
    Vector<double> rowShares;
    PixelBox sampleBox;
    std::array<SourceRow, 2> sourceRows;
    Vector<Rgba8> mixedRow;
    const Rgba8* current = nullptr;
    double currentShare = 0.0;
};
} // namespace eacp::Canvas
