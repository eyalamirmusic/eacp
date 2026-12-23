#pragma once

#include <eacp/GPU/GPU.h>

namespace eacp::CanvasGPU
{
// Per pixel row, the words the coverage kernel's scratch buffer holds for a row
// of `pieces` edge pieces on a bitmap `width` wide.
std::int64_t coverageScratchWords(int pieces, int width);

// accumulateCoverage of eacp-canvas for one fill, one thread per pixel row, in
// 32-bit integers only. Rows are records of four words: the first piece, the
// piece count and the row's scratch offset. Pieces are (x0, y0, x1, y1) in
// 1/4096 pixel, as EdgePiece holds them. Writes every row's coverage,
// rows from the top.
struct CoverageKernel final : GPU::ComputeProgram
{
    CoverageKernel();

    void define() override;

    GPU::Uniform<GPU::IntInputBuffer> pieces;
    GPU::Uniform<GPU::UIntInputBuffer> rows;
    GPU::Uniform<GPU::IntOutputBuffer> scratch;
    GPU::Uniform<GPU::UIntOutputBuffer> coverage;

    GPU::Uniform<GPU::UInt> width;
    GPU::Uniform<GPU::UInt> height;
    GPU::Uniform<GPU::UInt> evenOdd;

    EACP_SHADER(pieces, rows, scratch, coverage, width, height, evenOdd)
};

// One thread per pixel. paintMode: the coverage, multiplied by the clip when
// hasClip, lands source-over on the target. clipMode: the clip is multiplied by
// the coverage. setClipMode: the clip becomes the coverage.
struct PaintKernel final : GPU::ComputeProgram
{
    static constexpr unsigned paintMode = 0;
    static constexpr unsigned clipMode = 1;
    static constexpr unsigned setClipMode = 2;

    PaintKernel();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> coverage;
    GPU::Uniform<GPU::UIntOutputBuffer> clip;
    GPU::Uniform<GPU::UIntOutputBuffer> target;

    GPU::Uniform<GPU::UInt> pixelCount;
    GPU::Uniform<GPU::UInt> mode;
    GPU::Uniform<GPU::UInt> hasClip;

    EACP_SHADER(coverage, clip, target, pixelCount, mode, hasClip)
};
} // namespace eacp::CanvasGPU
