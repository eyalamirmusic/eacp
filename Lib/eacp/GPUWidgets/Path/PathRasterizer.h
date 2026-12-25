#pragma once

#include "CoverageBatch.h"
#include "Path.h"

#include <eacp/GPU/Texture/Texture.h>

namespace eacp::GPUWidgets
{
enum class FillRule
{
    NonZero,
    EvenOdd
};

// Rasterizes a Path's fill into an analytically antialiased coverage texture.
// See the module README for usage.
class PathRasterizer
{
public:
    PathRasterizer() = default;

    // Device pixels per path unit. Takes effect on the next setPath.
    void setScale(float pixelsPerUnit);
    constexpr float getScale() const { return scale; }

    // Sub-pixel offset of the path's origin, in device pixels. Takes effect on
    // the next setPath.
    void setPixelPhase(Graphics::Point phaseToUse);
    Graphics::Point getPixelPhase() const { return phase; }

    // CPU only: flattens the path; every sub-path is treated as closed.
    void setPath(const Path& path, FillRule rule = FillRule::NonZero);

    bool isEmpty() const;

    constexpr int getCoverageWidth() const { return coverageWidth; }
    constexpr int getCoverageHeight() const { return coverageHeight; }

    // In path units: the path's bounds snapped out to whole pixels, plus one.
    Graphics::Rect getCoveredBounds() const;

    // Excludes horizontal segments.
    int getSegmentCount() const;

    // (x0, y0, x1, y1) per segment, in coverage pixels.
    constexpr const Vector<float>& getSegments() const { return segments; }

    constexpr int getTileCount() const { return tilesWide * tilesHigh; }

    int getCellCount() const;

    // Computed on the CPU on first call.
    long long getSegmentTests() const;

    // Computed on the CPU on first call; at most getEntryBound().
    int getEntryCount() const;

    constexpr int getEntryBound() const { return entryBound; }

    // The texture must be created with computeWrite, be large enough, and
    // outlive the dispatch.
    void setTarget(const GPU::Texture& texture, int originXToUse, int originYToUse);

    void clearTarget();

    // Valid after a dispatch, and only while no target is set.
    const GPU::Texture& getCoverage() const;

    // End the compute pass before the render pass that samples the coverage.
    // For more than one path per frame, use a CoverageBatch.
    void dispatch(GPU::ComputePass& pass);

private:
    friend class CoverageBatch;

    // Null until a dispatch.
    const GPU::Texture* getTargetTexture() const;

    void clearPath();
    void ensureOwnTexture();
    void countTiles() const;

    int boundEntriesOf(float fromX, float fromY, float toX, float toY) const;

    std::optional<CoverageBatch> solo;
    std::optional<GPU::Texture> coverageTexture;

    Vector<float> segments;

    const GPU::Texture* target = nullptr;
    int originX = 0;
    int originY = 0;

    Graphics::Rect covered;
    float scale = 1.f;
    Graphics::Point phase;
    int coverageWidth = 0;
    int coverageHeight = 0;
    int tilesWide = 0;
    int tilesHigh = 0;
    int entryBound = 0;
    int evenOdd = 0;

    static constexpr long long notCounted = -1;
    mutable long long segmentTests = notCounted;
    mutable int entryCount = 0;

    bool soloStale = true;
};
} // namespace eacp::GPUWidgets
