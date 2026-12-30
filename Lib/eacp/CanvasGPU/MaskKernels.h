#pragma once

#include <eacp/Canvas/Mask.h>
#include <eacp/GPU/GPU.h>

#include <cstdint>
#include <functional>
#include <optional>

namespace eacp::CanvasGPU
{
// The pixels a mask covers, its first texel at `sourceLeft`, `sourceTop`.
struct MaskPiece
{
    Canvas::PixelBox box;
    int sourceLeft = 0;
    int sourceTop = 0;
};

// Lays out the coverage of pieces drawn in order: one of depth n + 1 overlaps one
// of depth n before it, so pieces of one depth are apart and share windows, and
// windows painted by increasing depth land the pieces in order.
class MaskPlan
{
public:
    static constexpr int mostPieces = 256;

    // Per piece: its first texel among all, its width, its corner in the texture,
    // its first coverage word and its window's width.
    static constexpr int recordWords = 6;

    // Whether pieces share windows, whose words between them stay 0, or each has its
    // own.
    explicit MaskPlan(bool sharesWindowsToUse = true)
        : sharesWindows(sharesWindowsToUse)
    {
    }

    // The largest side of a piece that is sure to fit an empty plan.
    static int largestSide(std::int64_t mostFuel);

    struct Window
    {
        Canvas::PixelBox box;
        int depth = 0;
        std::int64_t texels = 0;
        std::int64_t coverageBase = 0;
    };

    // False, with the plan as it was, once `piece` is one too many.
    bool add(const MaskPiece& piece, std::int64_t mostFuel);

    // Orders the windows by depth and places their coverage.
    void finish();

    // The texels copied, and the coverage words cleared and painted.
    std::int64_t fuel() const { return texels + 2 * coverageWords; }

    bool isEmpty() const { return pieces.empty(); }
    bool needsClear() const { return coverageWords != texels; }
    std::int64_t texelCount() const { return texels; }
    std::int64_t coverageWordCount() const { return coverageWords; }
    int pieceCount() const { return pieces.size(); }

    // The rest are for a finished plan.
    const Vector<Window>& getWindows() const { return windows; }
    void addRecords(Vector<std::uint32_t>& words, std::int64_t firstCoverage) const;

private:
    struct PlacedPiece
    {
        MaskPiece piece;
        int depth = 0;
        int window = 0;
    };

    int depthOf(const Canvas::PixelBox& box) const;
    std::optional<int> findWindow(const Canvas::PixelBox& box, int depth) const;

    bool sharesWindows = true;
    Vector<PlacedPiece> pieces;
    Vector<Window> windows;
    std::int64_t texels = 0;
    std::int64_t coverageWords = 0;
};

// Writes a word for each texel of a MaskPlan's pieces to its coverage words: one
// thread per texel, its piece found by a binary search over the records.
struct PieceKernelBase : GPU::ComputeProgram
{
    GPU::Uniform<GPU::UIntInputBuffer> records;
    GPU::Uniform<GPU::UIntOutputBuffer> coverage;

    GPU::Uniform<GPU::UInt> firstTexel;
    GPU::Uniform<GPU::UInt> texelCount;
    GPU::Uniform<GPU::UInt> recordBase;
    GPU::Uniform<GPU::UInt> recordCount;

protected:
    using WordOfTexel =
        std::function<GPU::UInt(const GPU::UInt& column, const GPU::UInt& row)>;

    void definePieces(const WordOfTexel& wordOf);
};

// Copies the texels, packed red in the low byte and cut to `texelBits`.
struct MaskCopyKernel final : PieceKernelBase
{
    static constexpr unsigned redAlone = 0xffu;
    static constexpr unsigned everyChannel = 0xffffffffu;

    MaskCopyKernel();

    void define() override;

    GPU::Uniform<GPU::Texture2D> masks;
    GPU::Uniform<GPU::UInt> texelBits;

    EACP_SHADER(masks,
                records,
                coverage,
                firstTexel,
                texelCount,
                recordBase,
                recordCount,
                texelBits)
};

// How the pixels of an image's box sample its texture: the texture coordinates of the
// first pixel's centre, the step to the next, and the mip level of them all. For the
// transformed kernels `step` leads to the next pixel across and `downStep` to the next
// down, the coordinates kept from `leastUV` to `greatestUV`.
struct PixelSampling
{
    Array<float, 2> firstUV {};
    Array<float, 2> step {};
    Array<float, 2> downStep {};
    Array<float, 2> leastUV {0.f, 0.f};
    Array<float, 2> greatestUV {1.f, 1.f};
    float level = 0.f;
    Array<float, 4> tint {};
    Array<float, 4> mix {};
    bool isOpaque = false;
};

// Samples a texture once a pixel, the pieces' texels being pixels of the image's box,
// and writes a colour, red in the low byte.
struct SampleKernelBase : PieceKernelBase
{
    GPU::Uniform<GPU::Texture2D> image;
    GPU::Uniform<GPU::Float2> firstUV;
    GPU::Uniform<GPU::Float2> uvStep;
    GPU::Uniform<GPU::Float> level;
    GPU::Uniform<GPU::Float4> tint;
    GPU::Uniform<GPU::Float4> mixColour;

protected:
    SampleKernelBase();

    void setPlacementAndColours(const PixelSampling& sampling);
    void setPremultipliedTint(const Array<float, 4>& straightTint);
    GPU::Float4 sampledTexel(const GPU::UInt& column, const GPU::UInt& row);
    GPU::UInt straightColour(const GPU::Float4& texel);
    GPU::UInt premultipliedColour(const GPU::Float4& texel,
                                  const GPU::Float& leastAlpha);
};

// From texels of straight alpha to straight alpha.
struct TextureSampleKernel final : SampleKernelBase
{
    TextureSampleKernel();

    void define() override;
    void setSampling(const PixelSampling& sampling);

    EACP_SHADER(image,
                records,
                coverage,
                firstTexel,
                texelCount,
                recordBase,
                recordCount,
                firstUV,
                uvStep,
                level,
                tint,
                mixColour)
};

// From premultiplied texels, or opaque ones, to premultiplied alpha, no colour above it.
struct PremultipliedSampleKernel final : SampleKernelBase
{
    PremultipliedSampleKernel();

    void define() override;
    void setSampling(const PixelSampling& sampling);

    GPU::Uniform<GPU::Float> leastAlpha;

    EACP_SHADER(image,
                records,
                coverage,
                firstTexel,
                texelCount,
                recordBase,
                recordCount,
                firstUV,
                uvStep,
                level,
                tint,
                mixColour,
                leastAlpha)
};

struct TransformedSampleKernelBase : SampleKernelBase
{
    GPU::Uniform<GPU::Float2> uvDownStep;
    GPU::Uniform<GPU::Float2> leastUV;
    GPU::Uniform<GPU::Float2> greatestUV;

protected:
    void setTransformedPlacement(const PixelSampling& sampling);
    GPU::Float4 transformedTexel(const GPU::UInt& column, const GPU::UInt& row);
};

// TextureSampleKernel under any affine map.
struct TransformedTextureSampleKernel final : TransformedSampleKernelBase
{
    TransformedTextureSampleKernel();

    void define() override;
    void setSampling(const PixelSampling& sampling);

    EACP_SHADER(image,
                records,
                coverage,
                firstTexel,
                texelCount,
                recordBase,
                recordCount,
                firstUV,
                uvStep,
                uvDownStep,
                leastUV,
                greatestUV,
                level,
                tint,
                mixColour)
};

// PremultipliedSampleKernel under any affine map.
struct TransformedPremultipliedSampleKernel final : TransformedSampleKernelBase
{
    TransformedPremultipliedSampleKernel();

    void define() override;
    void setSampling(const PixelSampling& sampling);

    GPU::Uniform<GPU::Float> leastAlpha;

    EACP_SHADER(image,
                records,
                coverage,
                firstTexel,
                texelCount,
                recordBase,
                recordCount,
                firstUV,
                uvStep,
                uvDownStep,
                leastUV,
                greatestUV,
                level,
                tint,
                mixColour,
                leastAlpha)
};
} // namespace eacp::CanvasGPU
