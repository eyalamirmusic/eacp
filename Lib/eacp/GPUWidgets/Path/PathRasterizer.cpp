#include "PathRasterizer.h"

#include "CoverageKernel.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace eacp::GPUWidgets
{
namespace
{
constexpr auto tileSize = CoverageKernel::tileSize;

int tileOf(float coordinate)
{
    return (int) std::floor(coordinate / (float) tileSize);
}

int tileAfter(float coordinate)
{
    return (int) std::ceil(coordinate / (float) tileSize);
}

constexpr auto largestCount = std::numeric_limits<int>::max();
constexpr auto largestExactSide = (float) (1 << std::numeric_limits<float>::digits);

bool isCountable(float width, float height)
{
    auto isSide = [](float side) { return side > 0.f && side <= largestExactSide; };

    return isSide(width) && isSide(height)
           && std::ceil((double) width / tileSize) * height <= largestCount;
}

float xAt(const float* segment, float y, float slope)
{
    if (y == segment[3])
        return segment[2];

    return segment[0] + (y - segment[1]) * slope;
}

GPU::TextureDescriptor describeCoverage(int width, int height)
{
    auto descriptor = GPU::TextureDescriptor {};
    descriptor.width = width;
    descriptor.height = height;
    descriptor.format = coverageFormat();
    descriptor.computeWrite = true;
    return descriptor;
}

} // namespace

void PathRasterizer::setScale(float pixelsPerUnit)
{
    scale = pixelsPerUnit;
}

void PathRasterizer::setPixelPhase(Graphics::Point phaseToUse)
{
    phase = phaseToUse;
}

bool PathRasterizer::isEmpty() const
{
    return segments.empty() || coverageWidth <= 0 || coverageHeight <= 0;
}

Graphics::Rect PathRasterizer::getCoveredBounds() const
{
    return covered;
}

int PathRasterizer::getSegmentCount() const
{
    return segments.size() / 4;
}

const GPU::Texture& PathRasterizer::getCoverage() const
{
    return *coverageTexture;
}

void PathRasterizer::setTarget(const GPU::Texture& texture,
                               int originXToUse,
                               int originYToUse)
{
    target = &texture;
    originX = originXToUse;
    originY = originYToUse;
    soloStale = true;

    coverageTexture.reset();
}

void PathRasterizer::clearTarget()
{
    target = nullptr;
    originX = 0;
    originY = 0;
    soloStale = true;
}

const GPU::Texture* PathRasterizer::getTargetTexture() const
{
    if (target != nullptr)
        return target;

    return coverageTexture.has_value() ? &*coverageTexture : nullptr;
}

void PathRasterizer::clearPath()
{
    segments.clear();
    covered = {};
    coverageWidth = 0;
    coverageHeight = 0;
    tilesWide = 0;
    tilesHigh = 0;
    entryBound = 0;
    segmentTests = notCounted;
    soloStale = true;
}

void PathRasterizer::setPath(const Path& path, FillRule rule)
{
    clearPath();

    auto isPlaced =
        std::isfinite(scale) && std::isfinite(phase.x) && std::isfinite(phase.y);

    if (path.isEmpty() || scale <= 0.f || !isPlaced || !path.isFinite())
        return;

    auto bounds = path.getBounds();
    auto left = std::floor(bounds.x * scale + phase.x) - 1.f;
    auto top = std::floor(bounds.y * scale + phase.y) - 1.f;
    auto right = std::ceil((bounds.x + bounds.w) * scale + phase.x) + 1.f;
    auto bottom = std::ceil((bounds.y + bounds.h) * scale + phase.y) + 1.f;

    if (!isCountable(right - left, bottom - top))
        return;

    coverageWidth = (int) (right - left);
    coverageHeight = (int) (bottom - top);
    covered = {(left - phase.x) / scale,
               (top - phase.y) / scale,
               (right - left) / scale,
               (bottom - top) / scale};

    left -= phase.x;
    top -= phase.y;

    tilesWide = (coverageWidth + tileSize - 1) / tileSize;
    tilesHigh = (coverageHeight + tileSize - 1) / tileSize;

    auto entries = std::int64_t {0};

    for (const auto& sub: path.getSubPaths())
    {
        const auto& points = sub.points;

        if (points.size() < 2)
            continue;

        for (auto i = 0; i < points.size(); ++i)
        {
            const auto& from = points[i];
            const auto& to = points[(i + 1) % points.size()];

            auto fromY = from.y * scale - top;
            auto toY = to.y * scale - top;

            if (fromY == toY)
                continue;

            auto fromX = from.x * scale - left;
            auto toX = to.x * scale - left;

            segments.add(fromX);
            segments.add(fromY);
            segments.add(toX);
            segments.add(toY);

            entries += boundEntriesOf(fromX, fromY, toX, toY);
        }
    }

    if (entries > largestCount)
    {
        clearPath();
        return;
    }

    entryBound = (int) entries;
    evenOdd = rule == FillRule::EvenOdd ? 1 : 0;
}

int PathRasterizer::boundEntriesOf(float fromX,
                                   float fromY,
                                   float toX,
                                   float toY) const
{
    auto firstRow = std::max(tileOf(std::min(fromY, toY)), 0);
    auto lastRow = std::min(tileAfter(std::max(fromY, toY)) - 1, tilesHigh - 1);
    auto rows = lastRow - firstRow + 1;

    if (rows <= 0)
        return 0;

    auto width = std::abs(toX - fromX) / (float) tileSize;

    return std::min(rows * tilesWide, rows + (int) std::ceil(width));
}

int PathRasterizer::getCellCount() const
{
    return tilesWide * coverageHeight;
}

long long PathRasterizer::getSegmentTests() const
{
    countTiles();
    return segmentTests;
}

int PathRasterizer::getEntryCount() const
{
    countTiles();
    return entryCount;
}

void PathRasterizer::countTiles() const
{
    if (segmentTests != notCounted)
        return;

    segmentTests = 0;
    entryCount = 0;

    auto count = segments.size() / 4;

    for (auto index = 0; index < count; ++index)
    {
        const auto* segment = segments.data() + index * 4;

        auto topY = std::min(segment[1], segment[3]);
        auto bottomY = std::max(segment[1], segment[3]);
        auto slope = (segment[2] - segment[0]) / (segment[3] - segment[1]);

        auto firstRow = std::max(tileOf(topY), 0);
        auto lastRow = std::min(tileAfter(bottomY) - 1, tilesHigh - 1);

        for (auto row = firstRow; row <= lastRow; ++row)
        {
            auto bandTop = std::max(topY, (float) (row * tileSize));
            auto bandBottom = std::min(bottomY, (float) ((row + 1) * tileSize));

            if (bandBottom <= bandTop)
                continue;

            auto enters = xAt(segment, bandTop, slope);
            auto leaves = xAt(segment, bandBottom, slope);

            auto beyond = std::max(tileAfter(std::max(enters, leaves)), 0);
            auto firstColumn = std::max(tileOf(std::min(enters, leaves)), 0);
            auto lastColumn = std::min(beyond - 1, tilesWide - 1);

            auto rows = std::min(tileSize, coverageHeight - row * tileSize);

            for (auto column = firstColumn; column <= lastColumn; ++column)
            {
                segmentTests += (long long) rows
                                * (long long) std::min(
                                    tileSize, coverageWidth - column * tileSize);
                ++entryCount;
            }
        }
    }
}

void PathRasterizer::ensureOwnTexture()
{
    if (coverageTexture.has_value() && coverageTexture->width() == coverageWidth
        && coverageTexture->height() == coverageHeight)
        return;

    coverageTexture.emplace(GPU::Device::shared(),
                            describeCoverage(coverageWidth, coverageHeight),
                            nullptr);
}

void PathRasterizer::dispatch(GPU::ComputePass& pass)
{
    if (isEmpty())
        return;

    if (target == nullptr)
        ensureOwnTexture();

    if (!solo.has_value())
        solo.emplace();

    if (soloStale)
    {
        solo->begin(*getTargetTexture());
        solo->add(*this);
        soloStale = false;
    }

    solo->dispatch(pass);
}
} // namespace eacp::GPUWidgets
