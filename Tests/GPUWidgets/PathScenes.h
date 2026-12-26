#pragma once

#include "PathShapes.h"

#include <eacp/GPUWidgets/GPUWidgets.h>

#include <array>

// The batches CoverageBatchTests draws, gathered as plain arrays.
namespace eacp::GPUWidgets::cpu
{
struct SceneEntry
{
    Path path;
    FillRule rule = FillRule::NonZero;
    float scale = 2.f;
};

// CoverageBatch::add and upload, gathered by hand so both sides get the arrays
// and the sizes rather than the batch's private buffers.
struct Scene
{
    Vector<float> segments;
    Vector<float> records;
    Vector<float> segmentStarts;
    Vector<float> scanStarts;

    int paths = 0;
    int cells = 0;
    int tiles = 0;
    int entries = 0;
    int scanRows = 0;

    int segmentCount() const { return segments.size() / 4; }
    int tileSlots() const { return tiles + 1; }
};

inline Scene gather(const Vector<SceneEntry>& entries)
{
    auto scene = Scene {};

    for (const auto& entry: entries)
    {
        auto rasterizer = PathRasterizer {};
        rasterizer.setScale(entry.scale);
        rasterizer.setPath(entry.path, entry.rule);

        if (rasterizer.isEmpty())
            continue;

        scene.segmentStarts.add((float) scene.segmentCount());
        scene.scanStarts.add((float) scene.scanRows);

        scene.records.add((float) scene.cells);
        scene.records.add((float) rasterizer.getCoverageWidth());
        scene.records.add((float) rasterizer.getCoverageHeight());
        scene.records.add((float) scene.tiles);
        scene.records.add(entry.rule == FillRule::EvenOdd ? 1.f : 0.f);
        scene.records.add(0.f);
        scene.records.add(0.f);
        scene.records.add(0.f);

        for (auto value: rasterizer.getSegments())
            scene.segments.add(value);

        scene.cells += rasterizer.getCellCount();
        scene.tiles += rasterizer.getTileCount();
        scene.entries += rasterizer.getEntryBound();
        scene.scanRows += rasterizer.getCoverageHeight();
        ++scene.paths;
    }

    scene.segmentStarts.add((float) scene.segmentCount());
    scene.scanStarts.add((float) scene.scanRows);
    return scene;
}

// The batches CoverageBatchTests draws: mixed sizes and rules, backdrops of very
// different areas, and enough paths that the search has somewhere to go wrong.
inline Vector<SceneEntry> mixedBatch()
{
    using namespace shapes;

    auto entries = Vector<SceneEntry> {};
    entries.add({star({0.f, 0.f, 40.f, 40.f}, 5), FillRule::NonZero, 2.f});
    entries.add({ellipse({0.f, 0.f, 220.f, 130.f}), FillRule::NonZero, 2.f});
    entries.add({roundedRect({0.f, 0.f, 64.f, 90.f}, 12.f), FillRule::NonZero, 2.f});
    entries.add({star({0.f, 0.f, 150.f, 150.f}, 7), FillRule::EvenOdd, 2.f});
    return entries;
}

inline Vector<SceneEntry> veryDifferentBackdrops()
{
    using namespace shapes;

    auto entries = Vector<SceneEntry> {};
    entries.add({ellipse({0.f, 0.f, 700.f, 460.f}), FillRule::NonZero, 2.f});
    entries.add({star({0.f, 0.f, 36.f, 36.f}, 9), FillRule::EvenOdd, 2.f});
    entries.add({ellipse({0.f, 0.f, 640.f, 420.f}), FillRule::EvenOdd, 2.f});
    return entries;
}

inline Vector<SceneEntry> manyPaths()
{
    auto entries = Vector<SceneEntry> {};

    for (auto i = 0; i < 24; ++i)
    {
        auto size = 24.f + (float) (i % 6) * 11.f;
        auto rule = (i % 3) == 0 ? FillRule::EvenOdd : FillRule::NonZero;

        entries.add({shapes::star({0.f, 0.f, size, size}, 5 + i % 4), rule, 2.f});
    }

    return entries;
}

struct NamedScene
{
    const char* name;
    Vector<SceneEntry> (*entries)();
};

inline const auto scenes =
    std::array {NamedScene {"mixed", mixedBatch},
                NamedScene {"backdrops", veryDifferentBackdrops},
                NamedScene {"many", manyPaths}};
} // namespace eacp::GPUWidgets::cpu
