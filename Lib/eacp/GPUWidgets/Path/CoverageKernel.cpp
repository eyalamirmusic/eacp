#include "CoverageKernel.h"

namespace eacp::GPUWidgets
{
GPU::TextureFormat coverageFormat()
{
    static const auto format = []
    {
        auto mask = GPU::TextureFormat::R8Unorm;

        if (GPU::Device::shared().supportsComputeWrite(mask))
            return mask;

        return GPU::TextureFormat::RGBA8Unorm;
    }();

    return format;
}

GPU::UInt PathIndexedKernel::pathAt(const GPU::UInt& item)
{
    auto wanted = toFloat(item);
    auto lo = var(0);
    auto hi = var(pathCount);

    loop(lo < hi,
         [&]
         {
             auto mid = (lo.get() + hi.get()) >> 1;

             ifThen(
                 pathStarts[toUInt(mid)] <= wanted,
                 [&] { lo = mid + 1; },
                 [&] { hi = mid; });
         });

    return toUInt(max(lo.get(), 1) - 1);
}

GPU::Float4 PathIndexedKernel::recordShape(const GPU::UInt& path)
{
    return records.read4(recordAt(path));
}

GPU::Float4 PathIndexedKernel::recordPlace(const GPU::UInt& path)
{
    return records.read4(recordAt(path) + 1u);
}

GPU::UInt PathIndexedKernel::tilesWideOf(const GPU::UInt& width)
{
    return (width + (unsigned) (tileSize - 1)) / (unsigned) tileSize;
}

GPU::UInt PathIndexedKernel::recordAt(const GPU::UInt& path)
{
    return path * (unsigned) (recordFloats / 4);
}

CoverageKernel::CoverageKernel()
{
    compile();
}

void CoverageKernel::define()
{
    auto group = groupPosition();
    auto lane = localPosition();

    auto block = group.y * gridColumns + group.x;

    auto path = pathAt(block);

    auto shape = recordShape(path);
    auto place = recordPlace(path);

    auto cellBase = toUInt(shape.x());
    auto width = toUInt(shape.y());
    auto height = toUInt(shape.z());
    auto tileBase = toUInt(shape.w());

    auto originX = toUInt(place.y());
    auto originY = toUInt(place.z());

    auto blocksWide = (width + (unsigned) (blockSize - 1)) / (unsigned) blockSize;

    auto local = block - toUInt(pathStarts[path]);
    auto pixelX = (local % blocksWide) * (unsigned) blockSize + lane.x;
    auto pixelY = (local / blocksWide) * (unsigned) blockSize + lane.y;

    ifThen(pixelX < width && pixelY < height,
           [&]
           {
               auto value = coverageAt(pixelX,
                                       pixelY,
                                       tileBase,
                                       cellBase,
                                       height,
                                       tilesWideOf(width),
                                       place.x());

               write(coverage,
                     pixelX + originX,
                     pixelY + originY,
                     float4(value, value, value, value));
           });
}

GPU::Float CoverageKernel::coverageAt(const GPU::UInt& pixelX,
                                      const GPU::UInt& pixelY,
                                      const GPU::UInt& tileBase,
                                      const GPU::UInt& cellBase,
                                      const GPU::UInt& height,
                                      const GPU::UInt& tilesWide,
                                      const GPU::Float& evenOdd)
{
    auto x = toFloat(pixelX);
    auto y = toFloat(pixelY);

    auto column = pixelX / (unsigned) tileSize;
    auto tile = tileBase + (pixelY / (unsigned) tileSize) * tilesWide + column;

    auto winding = var(cellAt(cellBase + column * height + pixelY));

    auto index = var(tileOffsets.load(tile));
    auto last = var(tileOffsets.load(tile + 1u));

    loop(index.get() < last.get(),
         [&]
         {
             auto segment = tileSegments.read4(index.get());

             auto ax = segment.x() - x;
             auto ay = segment.y() - y;
             auto bx = segment.z() - x;
             auto by = segment.w() - y;

             auto low = clamp(min(ay, by), 0.f, 1.f);
             auto high = clamp(max(ay, by), 0.f, 1.f);
             auto spanHeight = high - low;

             ifThen(spanHeight > 0.f,
                    [&]
                    {
                        auto slope = 1.f / (by - ay);
                        auto xLow = ax + (low - ay) * slope * (bx - ax);
                        auto xHigh = ax + (high - ay) * slope * (bx - ax);

                        auto direction = select(by > ay, spanHeight, -spanHeight);
                        winding += direction * (1.f - meanClampedX(xLow, xHigh));
                    });

             index += 1u;
         });

    auto total = abs(winding.get());

    auto folded = fract(total * 0.5f) * 2.f;
    auto evenOddCoverage = min(folded, 2.f - folded);
    auto nonZeroCoverage = min(total, 1.f);

    return select(evenOdd != 0.f, evenOddCoverage, nonZeroCoverage);
}

GPU::Float CoverageKernel::cellAt(const GPU::UInt& index)
{
    return toFloat(toInt(cells.load(index))) * (1.f / backdropFixedScale);
}

GPU::Float CoverageKernel::meanClampedX(const GPU::Float& from, const GPU::Float& to)
{
    auto low = var(min(from, to));
    auto high = var(max(from, to));
    auto insideLow = var(clamp(low.get(), 0.f, 1.f));
    auto insideHigh = var(clamp(high.get(), 0.f, 1.f));

    auto run = high.get() - low.get();
    auto runInside = insideHigh.get() - insideLow.get();
    auto runPastOne = max(high.get() - max(low.get(), 1.f), 0.f);

    auto meanInside = (insideLow.get() + insideHigh.get()) * 0.5f;
    auto integral = runInside * meanInside + runPastOne;

    auto flat = run < 1e-6f;

    return select(flat, insideLow.get(), integral / select(flat, 1.f, run));
}
} // namespace eacp::GPUWidgets
