#pragma once

#include "BlendKernels.h"
#include "ImageReductionKernels.h"

#include <eacp/Canvas/Image.h>
#include <eacp/Canvas/TransformedImage.h>

#include <functional>

namespace eacp::CanvasGPU
{
// The words an upright image's draw uploads, in this order: the coverage of its
// first, inner and last columns in its first, inner and last rows; the tap of each
// column of its pixel box, then of each row; the tables of its reductions; and the
// source's samples, pixels of straight alpha row by row, red in the low byte. A tap is
// the sample's index, then the neighbour's index above the shift, both among the
// columns or rows uploaded or reduced.
struct ImageWords
{
    static constexpr int sharesPerAxis = 3;
    static constexpr int coverages = sharesPerAxis * sharesPerAxis;
    static constexpr int wordsPerTap = 2;
    static constexpr unsigned bitsOfShift = 3;
};

// The words any other image's draw uploads, in this order: its axes, across the image
// and then down it; the rows of its pixel box; its edge pixels, those it touches but
// does not cover wholly, row by row; the tables of its reductions; and the source's
// samples. Values of two words are 64-bit, the low word first.
struct TransformedImageWords
{
    // Of an axis, from its Canvas::ImageStepping.
    static constexpr int columnStep = 0;
    static constexpr int samples = 2;
    static constexpr int largestShift = 3;
    static constexpr int wordsPerAxis = 4;
    static constexpr int axes = 2 * wordsPerAxis;

    // Of a row: its columns, counted from the pixel box's left, the first edge pixel,
    // counted from the draw's first word, and where each axis starts.
    static constexpr int left = 0;
    static constexpr int fullLeft = 1;
    static constexpr int fullRight = 2;
    static constexpr int right = 3;
    static constexpr int edges = 4;
    static constexpr int startAcross = 5;
    static constexpr int startDown = 7;
    static constexpr int wordsPerRow = 9;

    // An edge pixel: its coverage, then the Canvas::ImageEnd of each axis.
    static constexpr unsigned bitsOfCoverage = 8;
    static constexpr unsigned bitsOfEnd = 2;
};

// What an image draw uploads and how the kernels reduce it: the first pass reads the
// uploaded samples, the second the first's output.
struct ImagePlan
{
    // Whether the words are TransformedImageWords or ImageWords.
    bool isTransformed = false;
    Vector<std::uint32_t> words;
    Vector<ReductionPass> passes;
    std::int64_t reducedWords = 0;

    // Where the sample the taps count as 0 would be, wrapping at 2^32: among the
    // reduced words, or without passes among the uploaded ones.
    std::uint32_t samplesBase = 0;
    int samplesAcross = 0;

    // The work of the passes, in units of CoverageLimits::submissionFuel.
    std::int64_t reductionFuel(const CoverageLimits& limits) const;

    // For a draw whose words start this far into the buffers.
    void moveBy(std::uint32_t uploadedWords, std::uint32_t wordsReduced);
};

// Whether an upright image that Canvas::ImageSampler can sample, drawn in a bitmap of
// `width` by `height`, stays within the limits, whatever a clip leaves of it. `rect`
// and `bottom` are ImageSampler's.
bool fitsImageLimits(const Canvas::ImageView& image,
                     const Canvas::Rect& rect,
                     double bottom,
                     Canvas::Interpolation quality,
                     int width,
                     int height);

// The same for any other image whose pixels in the bitmap lie in `pixelBox`, its
// samples being those of `samples`.
bool fitsImageLimits(const Canvas::ImageView& image,
                     const Canvas::ImageRows& samples,
                     const Canvas::PixelBox& pixelBox);

// For a sampler or grid whose pixel box is not empty.
ImagePlan planImage(const Canvas::ImageSampler& sampler);
ImagePlan planImage(Canvas::TransformedImageGrid& grid);

// The ImageWords, but for the samples, of an image that covers `width` by `height`
// whole pixels, a sample to each.
void addUnscaledImageWords(Vector<std::uint32_t>& words, int width, int height);
constexpr std::int64_t unscaledImageWords(int width, int height)
{
    return ImageWords::coverages
           + ((std::int64_t) width + height) * ImageWords::wordsPerTap;
}

// An image, one thread per pixel of a rectangle of the canvas (rows from the top)
// within the image's pixel box, its plan's words from word `imageBase` on and its
// samples from word `samplesBase` of `samples` on, premultiplied unless
// `samplesAreStraight`. The clip and the target are found as LandingKernelBase finds
// them.
struct ImageKernelBase : BlendKernelBase
{
    GPU::Uniform<GPU::UIntInputBuffer> image;
    GPU::Uniform<GPU::UIntInputBuffer> samples;
    GPU::Uniform<GPU::UIntInputBuffer> clip;
    GPU::Uniform<GPU::UIntOutputBuffer> target;

    GPU::Uniform<GPU::UInt> firstPixel;
    GPU::Uniform<GPU::UInt> pixelCount;
    GPU::Uniform<GPU::UInt> rectLeft;
    GPU::Uniform<GPU::UInt> rectTop;
    GPU::Uniform<GPU::UInt> rectWidth;
    GPU::Uniform<GPU::UInt> imageBase;
    GPU::Uniform<GPU::UInt> imageLeft;
    GPU::Uniform<GPU::UInt> imageTop;
    GPU::Uniform<GPU::UInt> imageWidth;
    GPU::Uniform<GPU::UInt> imageHeight;
    GPU::Uniform<GPU::UInt> samplesBase;
    GPU::Uniform<GPU::UInt> samplesAcross;
    GPU::Uniform<GPU::UInt> samplesAreStraight;
    GPU::Uniform<GPU::UInt> clipped;
    GPU::Uniform<GPU::UInt> clipBase;
    GPU::Uniform<GPU::UInt> clipWidth;
    GPU::Uniform<GPU::UInt> targetBase;
    GPU::Uniform<GPU::UInt> targetWidth;
    GPU::Uniform<GPU::UInt> alpha;
    GPU::Uniform<GPU::UInt> blend;
    GPU::Uniform<GPU::UInt> byLayerRule;

    EACP_SHADER(image,
                samples,
                clip,
                target,
                firstPixel,
                pixelCount,
                rectLeft,
                rectTop,
                rectWidth,
                imageBase,
                imageLeft,
                imageTop,
                imageWidth,
                imageHeight,
                samplesBase,
                samplesAcross,
                samplesAreStraight,
                clipped,
                clipBase,
                clipWidth,
                targetBase,
                targetWidth,
                alpha,
                blend,
                byLayerRule)

protected:
    // An axis's Canvas::ImageTap, whose neighbour is its sample where the shift is 0.
    struct Tap
    {
        GPU::UInt sample;
        GPU::UInt neighbour;
        GPU::UInt shift;
    };

    // A pixel's coverage before the clip, and what defines its colour where it shows.
    struct SampledPixel
    {
        GPU::UInt coverage;
        std::function<GPU::UInt()> colour;
    };

    // For a column and row of the image's pixel box.
    using PixelSource =
        std::function<SampledPixel(const GPU::UInt& column, const GPU::UInt& row)>;

    void definePixel(const PixelSource& source,
                     const std::function<GPU::UInt(const Pixels& pixels)>& land);
    GPU::UInt sampledColour(const Tap& column, const Tap& row);
};

struct UprightImageKernelBase : ImageKernelBase
{
protected:
    PixelSource defineSource();

private:
    Tap tapAt(const GPU::UInt& word);
};

// An upright image in the basic blends (isBasicBlend).
struct ImageKernel final : UprightImageKernelBase
{
    ImageKernel();

    void define() override;
};

// An upright image in every other blend.
struct AdvancedImageKernel final : UprightImageKernelBase
{
    AdvancedImageKernel();

    void define() override;
};

// Steps the positions of Canvas::ImageStepping in 32-bit words.
struct TransformedImageKernelBase : ImageKernelBase
{
protected:
    PixelSource defineSource();

private:
    // `end` a Canvas::ImageEnd.
    Tap tapAt(const GPU::UInt2& position,
              const GPU::UInt& sampleCount,
              const GPU::UInt& largestShift,
              const GPU::UInt& end);
};

// Any other image in the basic blends.
struct TransformedImageKernel final : TransformedImageKernelBase
{
    TransformedImageKernel();

    void define() override;
};

// Any other image in every other blend.
struct AdvancedTransformedImageKernel final : TransformedImageKernelBase
{
    AdvancedTransformedImageKernel();

    void define() override;
};
} // namespace eacp::CanvasGPU
