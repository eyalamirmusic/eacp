#pragma once

#include "ImagePosition.h"
#include "ImageReduction.h"
#include "Mask.h"
#include "Path.h"

namespace eacp::Canvas
{
// The end of an axis that cuts through a pixel, which takes the end's sample alone.
enum class ImageEnd
{
    none,
    first,
    last
};

// The positions along one axis of an image in a row of pixels, 32.32 fixed point and
// wrapping: `rowStart` in the first column of the pixel box, `columnStep` more in
// each next one.
struct ImageStepping
{
    std::int64_t positionAt(int columnInBox) const;

    // For a pixel no end cuts through.
    ImageTap tapAt(int columnInBox) const;

    int samples = 0;

    // Neighbours mixed in by a larger shift are left out.
    int largestShift = 0;
    std::int64_t columnStep = 0;
    std::int64_t rowStart = 0;
};

// Which samples, reduced or not, each pixel takes from an image drawn over a
// rectangle under any invertible transform, and how much of the pixel they cover.
class TransformedImageGrid
{
public:
    // Whether the image and rectangle hold pixels and the transform can be inverted.
    // `toBitmap` maps the rectangle's space, y up, to pixels, y down.
    static bool canSample(const ImageView& image,
                          const Rect& rect,
                          const Transform& toBitmap);

    // The box around the pixels of the area the image touches by more than
    // `leastReach`, a part of a pixel.
    static PixelBox pixelBoxOf(const Rect& rect,
                               const Transform& toBitmap,
                               const PixelBox& area,
                               double leastReach = 0.0);

    // The rows that the samples are read from.
    static ImageRows rowsOf(const ImageView& image,
                            const Rect& rect,
                            const Transform& toBitmap,
                            Interpolation quality);

    // For an image that `canSample`.
    TransformedImageGrid(const ImageView& image,
                         const Rect& rect,
                         const Transform& toBitmap,
                         Interpolation quality,
                         const PixelBox& area,
                         double leastReachToUse = 0.0);

    const PixelBox& getPixelBox() const { return box; }

    // Unless the pixel box is empty: every sample the taps read, and the rows with
    // these selected.
    const PixelBox& getSampleBox() const { return sampleBox; }
    ImageRows& getSamples() { return samples; }
    const ImageRows& getSamples() const { return samples; }

    // Before the calls below, for a row in the pixel box.
    void setRow(int rowFromTop);

    // The columns the image touches in the row, from the first to one past the last,
    // and those among them it covers wholly.
    const std::array<int, 2>& getColumns() const { return columns; }
    const std::array<int, 2>& getFullColumns() const { return fullColumns; }

    int coverageAt(int x) const;

    // None in the full columns.
    ImageEnd columnEndAt(int x) const;
    ImageEnd rowEndAt(int x) const;

    ImageTap columnTapAt(int x) const;
    ImageTap rowTapAt(int x) const;

    const ImageStepping& getColumnStepping() const { return across.stepping; }
    const ImageStepping& getRowStepping() const { return down.stepping; }

protected:
    // How the position along one side of the image changes over the pixels.
    struct Axis
    {
        Axis() = default;
        Axis(int samples, double perColumnToUse, double perRowToUse, Point origin);

        double at(double x, double y) const;
        void startAt(const PixelBox& box);
        void setRow(int row, const PixelBox& box);
        bool isNearest() const { return stepping.largestShift == 0; }
        void takeNearest() { stepping.largestShift = 0; }
        void takeEveryShare() { stepping.largestShift = smallestShift; }

        // Leaves out the least share, for an unscaled axis.
        void leaveOutSmallestShare();

        // How much of the pixel lies between the image's ends along this axis, and
        // the same as it is drawn, a little less where partial.
        double exactShareAt(int x) const;
        double shareAt(int x) const;
        bool isFullAt(int x) const;
        ImageEnd endAt(int x) const;

        // The samples that the pixels of a box may be drawn from.
        std::array<int, 2> samplesFor(const PixelBox& box) const;

        ImageStepping stepping;
        double perColumn = 0.0;
        double perRow = 0.0;
        double offset = 0.0;
        double samplesAcrossPixel = 0.0;
        std::int64_t first = 0;
        std::int64_t rowStep = 0;
        double rowPosition = 0.0;
    };

    // The sides of a sample in pixels, and where the first one's corner is.
    struct SampleMatrix
    {
        SampleMatrix(int width,
                     int height,
                     const Rect& rect,
                     const Transform& toBitmap);

        bool isInvertible() const;
        std::array<Axis, 2> inverted(int width, int height) const;

        Point across;
        Point down;
        Point origin;
    };

    static std::array<Point, 4> cornersOf(const Rect& rect,
                                          const Transform& toBitmap);
    std::array<int, 2> columnsTouchedIn(int row) const;
    bool isFull(int x) const;
    ImageTap tapAt(const ImageStepping& stepping, ImageEnd end, int x) const;

    double leastReach = 0.0;
    std::array<Point, 4> corners;
    PixelBox box;
    ImageRows samples;
    PixelBox sampleBox;
    Axis across;
    Axis down;
    std::array<int, 2> columns = {};
    std::array<int, 2> fullColumns = {};
};

// An image drawn over a rectangle under any invertible transform, a row at a time:
// its premultiplied colours and how much of each pixel it covers.
class TransformedImageSampler : public TransformedImageGrid
{
public:
    // As TransformedImageGrid.
    TransformedImageSampler(const ImageView& imageToUse,
                            const Rect& rect,
                            const Transform& toBitmap,
                            Interpolation quality,
                            const PixelBox& area,
                            double leastReachToUse = 0.0);

    // After setRow, for one of its columns.
    Rgba8 at(int x) const;

protected:
    Rgba8 sampleAt(int column, int row) const;

private:
    void reduce();

    ImageView image;

    // The reduced samples of the sample box, if there is a reduction.
    Vector<Rgba8> reducedSamples;
};
} // namespace eacp::Canvas
