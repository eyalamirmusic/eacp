#include "Rasterizer.h"

namespace eacp::Canvas
{
namespace
{
struct FlatPath
{
    Vector<Polygon> polygons;
    std::optional<SubpixelBox> box {};
};

FlatPath flattenOrFindBox(const Path& path)
{
    auto hasCurves = false;

    for (const auto& element: path.getElements())
        hasCurves =
            hasCurves || element.verb == Verb::quad || element.verb == Verb::cubic;

    auto flat = FlatPath {.polygons = flatten(path)};

    if (!hasCurves)
        flat.box = findAxisAlignedBox(flat.polygons);

    return flat;
}
} // namespace

Mask rasterize(const Path& path, FillRule rule, int width, int height)
{
    auto flat = flattenOrFindBox(path);

    if (flat.box)
        return rasterizeBox(*flat.box, width, height);

    return accumulateCoverage(buildEdgePieces(flat.polygons, width, height), rule);
}

UnfinishedMask beginRasterize(const Path& path, FillRule rule, int width, int height)
{
    auto flat = flattenOrFindBox(path);

    if (flat.box)
        return {.mask = rasterizeBox(*flat.box, width, height)};

    return {.mask = Mask {width, height},
            .polygons = std::move(flat.polygons),
            .rule = rule};
}

Mask rasterize(const Vector<Polygon>& polygons, FillRule rule, int width, int height)
{
    auto box = findAxisAlignedBox(polygons);

    if (box && haveFinitePoints(polygons))
        return rasterizeBox(*box, width, height);

    return accumulateCoverage(buildEdgePieces(polygons, width, height), rule);
}
} // namespace eacp::Canvas
