#pragma once

#include "ImagePosition.h"
#include "ImageReduction.h"
#include "Mask.h"
#include "Path.h"

namespace eacp::Canvas
{
// An image drawn over a rectangle under any invertible transform, a row at a time:
// its premultiplied colours and how much of each pixel it covers.
class TransformedImageSampler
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

    TransformedImageSampler(const ImageView& imageToUse,
                            const Rect& rect,
                            const Transform& toBitmap,
                            Interpolation quality,
                            const PixelBox& area,
                            double leastReachToUse = 0.0);

    // The box around the pixels of the area the image touches.
    const PixelBox& getPixelBox() const { return box; }

    // Before the calls below, for a row in the pixel box.
    void setRow(int rowFromTop);

    // The columns the image touches in the row, from the first to one past the last.
    std::array<int, 2> getColumns() const { return columns; }
    Rgba8 at(int x) const;
    int coverageAt(int x) const;

protected:
    // How the position along one side of the image changes over the pixels.
    struct Axis
    {
        Axis() = default;
        Axis(int samplesToUse,
             double perColumnToUse,
             double perRowToUse,
             Point origin);

        double at(double x, double y) const;
        void startAt(const PixelBox& box);
        void setRow(int row, const PixelBox& box);

        // How much of the pixel lies between the image's ends along this axis, and
        // the same as it is drawn, a little less where partial.
        double exactShareAt(int x) const;
        double shareAt(int x) const;
        bool isFullAt(int x) const;

        // In samples with 32 bits of fraction.
        std::int64_t positionAt(int x) const;
        ImageTap tapAt(int x) const;

        // The end sample alone, where an end of the image cuts through the pixel.
        ImageTap tapAtEdge(int x) const;

        // The samples that the pixels of a box may be drawn from.
        std::array<int, 2> samplesFor(const PixelBox& box) const;

        int samples = 0;
        double perColumn = 0.0;
        double perRow = 0.0;
        double offset = 0.0;
        double samplesAcrossPixel = 0.0;
        bool isNearest = false;
        bool isUnscaled = false;

        std::int64_t first = 0;
        std::int64_t columnStep = 0;
        std::int64_t rowStep = 0;
        int firstColumn = 0;

        double rowPosition = 0.0;
        std::int64_t rowFirst = 0;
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
    bool isFull(int x) const { return x >= fullColumns[0] && x < fullColumns[1]; }
    void reduce(ImageRows& reduced);
    Rgba8 sampleAt(int column, int row) const;

    ImageView image;
    double leastReach = 0.0;
    std::array<Point, 4> corners;
    PixelBox box;
    Axis across;
    Axis down;

    // The reduced samples from firstColumn and firstRow on, if there is a reduction.
    Vector<Rgba8> reducedSamples;
    int firstColumn = 0;
    int firstRow = 0;
    int samplesPerRow = 0;

    std::array<int, 2> columns = {};
    std::array<int, 2> fullColumns = {};
};
} // namespace eacp::Canvas
