#pragma once

#include <eacp/Canvas/Mask.h>
#include <eacp/GPU/GPU.h>

#include <cstdint>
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

    Vector<PlacedPiece> pieces;
    Vector<Window> windows;
    std::int64_t texels = 0;
    std::int64_t coverageWords = 0;
};

// Copies the texels of a MaskPlan's pieces to its coverage words, a byte each: one
// thread per texel, its piece found by a binary search over the records.
struct MaskCopyKernel final : GPU::ComputeProgram
{
    MaskCopyKernel();

    void define() override;

    GPU::Uniform<GPU::Texture2D> masks;
    GPU::Uniform<GPU::UIntInputBuffer> records;
    GPU::Uniform<GPU::UIntOutputBuffer> coverage;

    GPU::Uniform<GPU::UInt> firstTexel;
    GPU::Uniform<GPU::UInt> texelCount;
    GPU::Uniform<GPU::UInt> recordBase;
    GPU::Uniform<GPU::UInt> recordCount;

    EACP_SHADER(
        masks, records, coverage, firstTexel, texelCount, recordBase, recordCount)
};
} // namespace eacp::CanvasGPU
