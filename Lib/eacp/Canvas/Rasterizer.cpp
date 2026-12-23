#include "Rasterizer.h"

namespace eacp::Canvas
{
Mask rasterize(const Path& path, FillRule rule, int width, int height)
{
    auto hasCurves = false;

    for (const auto& element: path.getElements())
        hasCurves =
            hasCurves || element.verb == Verb::quad || element.verb == Verb::cubic;

    auto polygons = flatten(path);

    if (!hasCurves)
        if (auto box = findAxisAlignedBox(polygons))
            return rasterizeBox(*box, width, height);

    return accumulateCoverage(buildEdgePieces(polygons, width, height), rule);
}

Mask rasterize(const Vector<Polygon>& polygons, FillRule rule, int width, int height)
{
    if (auto box = findAxisAlignedBox(polygons))
        return rasterizeBox(*box, width, height);

    return accumulateCoverage(buildEdgePieces(polygons, width, height), rule);
}
} // namespace eacp::Canvas
