#include "NativeBinCount.h"

#include <eacp/GPU/CpuCompute/NativeKernelSupport.h>

namespace CpuComputeTests
{
using namespace eacp::GPU::CpuCompute;
using namespace eacp::GPU::CpuCompute::Native;

namespace
{
struct BinCount
{
    explicit BinCount(const NativeDispatch& dispatch)
        : segments(dispatch.slots[0])
        , records(dispatch.slots[1])
        , pathStarts(dispatch.slots[2])
        , cells(dispatch.slots[3])
        , tileCounts(dispatch.slots[4])
        , mode(uniformWord(dispatch, 0))
        , pathCount(uniformInt(dispatch, 2))
    {
    }

    void run(Word thread, Word activeLanes) const;

    NativeSlot segments;
    NativeSlot records;
    NativeSlot pathStarts;
    NativeSlot cells;
    NativeSlot tileCounts;
    Word mode;
    I32 pathCount;
};

void BinCount::run(Word thread, Word activeLanes) const
{
    constexpr auto countMode = Word {0};

    auto zero = I32::broadcast(0);
    auto one = I32::broadcast(1);
    auto oneUnsigned = U32::broadcast(1u);
    auto two = U32::broadcast(2u);
    auto four = U32::broadcast(4u);
    auto fifteen = U32::broadcast(15u);
    auto zeroFloat = F32::broadcast(0.0f);
    auto half = F32::broadcast(0.5f);
    auto tileEdge = F32::broadcast(16.0f);
    auto tilesPerPixel = F32::broadcast(0.0625f);
    auto downward = F32::broadcast(1048576.0f);
    auto upward = F32::broadcast(-1048576.0f);

    auto active = leadingLanes(activeLanes);
    auto threadLanes = U32::laneIndices(thread);
    auto wanted = threadLanes.toFloat();

    auto low = zero;
    auto high = pathCount;
    auto searching = active & (low < high);

    while (searching.any())
    {
        auto lowPlusHigh = low + high;
        auto middle = lowPlusHigh >> 1;
        auto middleIndex = middle.asUnsigned();
        auto start = gatherActive(pathStarts, middleIndex, searching);
        auto isStartReached = start <= wanted;

        if (auto reached = searching & isStartReached; reached.any())
        {
            auto pastMiddle = middle + one;
            assign(low, pastMiddle, reached);
        }

        if (auto notReached = searching.andNot(isStartReached); notReached.any())
        {
            assign(high, middle, notReached);
        }

        searching = searching & (low < high);
    }

    auto pathsStarted = I32::max(low, one);
    auto path = (pathsStarted - one).asUnsigned();
    auto record = path * two;
    auto recordElement = record * four;
    auto shape = gatherFourActive(records, recordElement, active);

    auto cellBase = shape.x.toUnsigned();
    auto height = shape.z.toUnsigned();
    auto width = shape.y.toUnsigned();
    auto paddedWidth = width + fifteen;
    auto tilesWide = paddedWidth >> 4;
    auto paddedHeight = height + fifteen;
    auto tilesHigh = paddedHeight >> 4;
    auto tileBase = shape.w.toUnsigned();

    auto segmentElement = threadLanes * four;
    auto segment = gatherFourActive(segments, segmentElement, active);

    auto topY = F32::fmin(segment.y, segment.w);
    auto bottomY = F32::fmax(segment.y, segment.w);
    auto spanX = segment.z - segment.x;
    auto spanY = segment.w - segment.y;
    auto slope = spanX / spanY;
    auto isDownward = segment.w > segment.y;
    auto winding = select(isDownward, downward, upward);

    auto topInTiles = topY * tilesPerPixel;
    auto topTile = F32::floor(topInTiles).toSigned();
    auto row = I32::max(topTile, zero);
    auto bottomInTiles = bottomY * tilesPerPixel;
    auto tileAfterBottom = F32::ceil(bottomInTiles).toSigned();
    auto bottomTile = tileAfterBottom - one;
    auto lastTileHigh = tilesHigh.asSigned() - one;
    auto lastRow = I32::min(bottomTile, lastTileHigh);
    auto inRows = active & (row <= lastRow);

    while (inRows.any())
    {
        auto rowTop = row.toFloat() * tileEdge;
        auto bandTop = F32::fmax(topY, rowTop);
        auto nextRow = row + one;
        auto rowBottom = nextRow.toFloat() * tileEdge;
        auto bandBottom = F32::fmin(bottomY, rowBottom);

        if (auto inBand = inRows & (bandBottom > bandTop); inBand.any())
        {
            auto topOffset = bandTop - segment.y;
            auto topShift = topOffset * slope;
            auto topX = segment.x + topShift;
            auto isTopTheEnd = bandTop == segment.w;
            auto enters = select(isTopTheEnd, segment.z, topX);
            auto bottomOffset = bandBottom - segment.y;
            auto bottomShift = bottomOffset * slope;
            auto bottomX = segment.x + bottomShift;
            auto isBottomTheEnd = bandBottom == segment.w;
            auto leaves = select(isBottomTheEnd, segment.z, bottomX);

            auto rightmost = F32::fmax(enters, leaves);
            auto rightInTiles = rightmost * tilesPerPixel;
            auto tileAfterRight = F32::ceil(rightInTiles).toSigned();
            auto beyond = I32::max(tileAfterRight, zero);

            if (mode == countMode)
            {
                auto crossingColumn = beyond.asUnsigned();
                auto isInside = crossingColumn < tilesWide;

                if (auto crossing = inBand & isInside; crossing.any())
                {
                    auto columnOffset = crossingColumn * height;
                    auto columnBase = cellBase + columnOffset;
                    auto firstPixel = F32::floor(bandTop).toSigned();
                    auto pixel = I32::max(firstPixel, zero);
                    auto pixelAfterBand = F32::ceil(bandBottom).toSigned();
                    auto endPixel = I32::min(pixelAfterBand, height.asSigned());
                    auto inPixels = crossing & (pixel < endPixel);

                    while (inPixels.any())
                    {
                        auto nextPixel = pixel + one;
                        auto pixelBottom =
                            F32::fmin(bandBottom, nextPixel.toFloat());
                        auto pixelTop = F32::fmax(bandTop, pixel.toFloat());
                        auto covered = pixelBottom - pixelTop;

                        if (auto isCovered = inPixels & (covered > zeroFloat);
                            isCovered.any())
                        {
                            auto cell = columnBase + pixel.asUnsigned();
                            auto wound = covered * winding;
                            auto scaled = wound + half;
                            auto rounded = F32::floor(scaled).toSigned();
                            atomicAdd(cells, cell, rounded.asUnsigned(), isCovered);
                        }

                        assign(pixel, nextPixel, inPixels);
                        inPixels = inPixels & (pixel < endPixel);
                    }
                }
            }

            auto leftmost = F32::fmin(enters, leaves);
            auto leftInTiles = leftmost * tilesPerPixel;
            auto leftTile = F32::floor(leftInTiles).toSigned();
            auto column = I32::max(leftTile, zero);
            auto rightTile = beyond - one;
            auto lastTileWide = tilesWide.asSigned() - one;
            auto lastColumn = I32::min(rightTile, lastTileWide);
            auto inColumns = inBand & (column <= lastColumn);

            while (inColumns.any())
            {
                if (mode == countMode)
                {
                    auto rowOffset = row.asUnsigned() * tilesWide;
                    auto rowBase = tileBase + rowOffset;
                    auto tile = rowBase + column.asUnsigned();
                    atomicAdd(tileCounts, tile, oneUnsigned, inColumns);
                }

                auto nextColumn = column + one;
                assign(column, nextColumn, inColumns);
                inColumns = inColumns & (column <= lastColumn);
            }
        }

        assign(row, nextRow, inRows);
        inRows = inRows & (row <= lastRow);
    }
}
} // namespace

void nativeBinCount(const NativeDispatch& dispatch, NativeGroupRange groups)
{
    constexpr auto groupWidth = Word {64};

    auto kernel = BinCount {dispatch};

    while (groups.begin < groups.end)
    {
        auto threads = takeThreadRow(groups, dispatch, groupWidth);

        forEachRegister(threads.begin,
                        threads.end,
                        [&](Word thread, Word activeLanes)
                        { kernel.run(thread, activeLanes); });
    }
}
} // namespace CpuComputeTests
