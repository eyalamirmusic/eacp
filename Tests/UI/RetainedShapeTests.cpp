#include "Common.h"

#include <eacp/GPU/GPU.h>

#include <NanoTest/NanoTest.h>

#include <cmath>
#include <functional>
#include <optional>

// ShapeBatch's retained blocks: drawn once and kept on the GPU, drawn again
// without their draw code while their key and version hold, moved by a
// transform without being recorded, freed when not reached, and in paint order
// with the immediate shapes around them. The pixels are checked against the
// same shapes drawn immediately, which is the property that matters most:
// retaining is an optimisation, and an optimisation that changes the picture
// is a bug.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace RetainedShapeTests
{
using AffineTransform = GPUWidgets::AffineTransform;

const auto black = Color {0.f, 0.f, 0.f, 1.f};
const auto green = Color {0.f, 1.f, 0.f, 1.f};

// A view that draws whatever `draw` asks through one ShapeBatch kept across
// renders, so every renderToImage is one frame of a retained scene.
struct Scene final : GPU::GPUView
{
    Scene()
    {
        setSampleCount(1);
        setBounds({0.f, 0.f, 120.f, 80.f});
    }

    void render(GPU::Frame& frame) override
    {
        auto size = frame.logicalSize();
        auto scale = frame.backingScale();
        auto pass = frame.beginPass({black});

        if (!shapes)
            shapes.emplace(atlas, ramps, size, scale, sampleCount());

        shapes->setLogicalSize(size);
        shapes->setPixelScale(scale);
        shapes->begin(pass, view);
        draw(*shapes);
        shapes->end();

        stats = shapes->getRetainStats();
    }

    eacp::Graphics::Image frame() { return renderToImage(1.f); }

    std::function<void(ShapeBatch&)> draw = [](ShapeBatch&) {};
    AffineTransform view;
    RetainStats stats;

    CoverageAtlas atlas;
    GradientRamps ramps;
    std::optional<ShapeBatch> shapes;
};

bool isColour(const Color& actual, const Color& expected)
{
    auto near = [](float a, float b) { return std::abs(a - b) < 0.02f; };
    return near(actual.r, expected.r) && near(actual.g, expected.g)
           && near(actual.b, expected.b);
}

bool sameImage(const eacp::Graphics::Image& a, const eacp::Graphics::Image& b)
{
    if (a.width() != b.width() || a.height() != b.height())
        return false;

    for (auto y = 0; y < a.height(); ++y)
    {
        for (auto x = 0; x < a.width(); ++x)
        {
            auto first = a.at(x, y);
            auto second = b.at(x, y);

            if (first.r != second.r || first.g != second.g || first.b != second.b
                || first.a != second.a)
                return false;
        }
    }

    return true;
}

// Every primitive the batch has, with fractional edges, round corners and an
// angled line, so a difference in any part of the shader shows.
void drawEverything(ShapeBatch& batch)
{
    batch.fillShadow({{12.f, 10.f, 40.f, 26.f}, 6.f, {0.f, 3.f}, 6.f},
                     {0.f, 0.f, 0.f, 0.5f});
    batch.fillRect({12.f, 10.f, 40.f, 26.f}, {0.9f, 0.3f, 0.2f, 1.f}, 6.f);
    batch.drawRect({60.3f, 8.7f, 44.f, 30.f}, {0.2f, 0.8f, 0.9f, 1.f}, 2.5f, 7.f);
    batch.drawRect({60.f, 44.f, 50.f, 26.f},
                   {0.9f, 0.9f, 0.2f, 0.8f},
                   BorderWidths {1.f, 3.f, 5.f, 2.f},
                   CornerRadii {8.f, 2.f, 10.f, 0.f});
    batch.drawLine({8.f, 70.f}, {52.f, 46.f}, {1.f, 1.f, 1.f, 0.9f}, 3.f);
    batch.fillRect({30.5f, 50.25f, 12.f, 12.f}, {0.4f, 0.4f, 1.f, 0.6f}, 0.f);
}

auto tRecordsOnce = test("RetainedShapes/recordsOnceAndNotAgainWhenUnchanged") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    auto runs = 0;

    scene.draw = [&](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}))
        {
            ++runs;
            batch.fillRect({10.f, 10.f, 30.f, 20.f}, red);
        }
    };

    auto first = scene.frame();
    check(runs == 1);
    check(scene.stats.recorded == 1);
    check(scene.stats.instancesChanged == 1);

    auto second = scene.frame();
    check(runs == 1, "an unchanged block is not drawn again");
    check(scene.stats.visited == 1);
    check(scene.stats.recorded == 0);
    check(scene.stats.instancesChanged == 0);
    check(scene.stats.retainedDraws == 1, "but it is still on the screen");
    check(isColour(second.at(20, 20), red));
    check(sameImage(first, second));
};

auto tVersionBump = test("RetainedShapes/recordsAgainWhenTheVersionChanges") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    auto runs = 0;
    auto version = std::uint64_t {1};
    auto colour = red;

    scene.draw = [&](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, version}))
        {
            ++runs;
            batch.fillRect({10.f, 10.f, 30.f, 20.f}, colour);
        }
    };

    scene.frame();
    scene.frame();
    check(runs == 1);

    version = 2;
    colour = blue;
    auto image = scene.frame();

    check(runs == 2);
    check(scene.stats.instancesChanged == 1);
    check(isColour(image.at(20, 20), blue));
};

auto tFreesUnvisited = test("RetainedShapes/freesBlocksNotReached") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    auto drawsSecond = true;

    scene.draw = [&](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}))
            batch.fillRect({10.f, 10.f, 20.f, 20.f}, red);

        if (drawsSecond)
            if (auto block = batch.retain({2, 1}))
                batch.fillRect({60.f, 10.f, 20.f, 20.f}, blue);
    };

    scene.frame();
    check(scene.shapes->getRetainedCount() == 2);

    drawsSecond = false;
    auto image = scene.frame();

    check(scene.stats.freed == 1);
    check(scene.shapes->getRetainedCount() == 1);
    check(isColour(image.at(20, 20), red));
    check(isColour(image.at(70, 20), black), "and a freed block is not drawn");
};

auto tPaintOrder =
    test("RetainedShapes/keepPaintOrderWithImmediateShapesBetween") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};

    scene.draw = [&](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}))
            batch.fillRect({10.f, 10.f, 40.f, 40.f}, red);

        batch.fillRect({30.f, 20.f, 40.f, 40.f}, blue);

        if (auto block = batch.retain({2, 1}))
            batch.fillRect({50.f, 30.f, 40.f, 40.f}, green);
    };

    for (auto frame = 0; frame < 3; ++frame)
    {
        auto image = scene.frame();

        check(isColour(image.at(15, 15), red));
        check(isColour(image.at(40, 30), blue), "immediate over the first block");
        check(isColour(image.at(60, 40), green), "the second block over it");
        check(scene.stats.retainedDraws == 2);
        check(scene.stats.immediateDraws == 1);
    }
};

auto tConsecutiveBlocksCoalesce =
    test("RetainedShapes/consecutiveBlocksAreOneDraw") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};

    scene.draw = [&](ShapeBatch& batch)
    {
        for (auto index = 0; index < 10; ++index)
            if (auto block = batch.retain({(std::uint64_t) index, 1}))
                batch.fillRect({(float) index * 10.f, 10.f, 8.f, 8.f}, red);
    };

    scene.frame();
    check(scene.stats.retainedDraws == 1);

    scene.frame();
    check(scene.stats.retainedDraws == 1);
    check(scene.stats.recorded == 0);
};

auto tTransformOnly =
    test("RetainedShapes/aTransformMovesABlockWithoutRecording") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    auto runs = 0;
    auto placement = AffineTransform {};

    scene.draw = [&](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}, placement))
        {
            ++runs;
            batch.fillRect({10.f, 10.f, 20.f, 20.f}, red);
        }
    };

    auto before = scene.frame();
    check(isColour(before.at(20, 20), red));

    placement = AffineTransform::translation(50.f, 0.f);
    auto after = scene.frame();

    check(runs == 1);
    check(scene.stats.instancesChanged == 0);
    check(scene.stats.transformsChanged == 1);
    check(isColour(after.at(70, 20), red));
    check(isColour(after.at(20, 20), black));
};

auto tUnkeyed = test("RetainedShapes/unkeyedBlocksUploadOnlyWhatChanged") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    auto runs = 0;
    auto colour = red;

    scene.draw = [&](ShapeBatch& batch)
    {
        if (auto block = batch.retain())
        {
            ++runs;
            batch.fillRect({10.f, 10.f, 20.f, 20.f}, colour);
            batch.fillRect({40.f, 10.f, 20.f, 20.f}, blue);
        }

        if (auto block = batch.retain({7}))
            batch.fillRect({70.f, 10.f, 20.f, 20.f}, green);
    };

    // One frame per buffer in flight, each of which catches up once.
    for (auto frame = 0; frame <= GPU::StreamingBuffers::framesInFlight; ++frame)
        scene.frame();

    auto image = scene.frame();

    check(runs == GPU::StreamingBuffers::framesInFlight + 2,
          "a block with no version is drawn every frame");
    check(scene.stats.recorded == 2);
    check(scene.stats.instancesChanged == 0);
    check(scene.stats.instancesUploaded == 0, "but nothing identical is uploaded");
    check(isColour(image.at(20, 20), red));
    check(isColour(image.at(80, 20), green));

    colour = green;
    image = scene.frame();

    check(scene.stats.instancesChanged == 1, "only the shape that changed");
    check(scene.stats.instancesUploaded == 1);
    check(isColour(image.at(20, 20), green));
};

auto tNesting = test("RetainedShapes/aNestedBlockMovesWithItsParent") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    auto parentRuns = 0;
    auto childRuns = 0;
    auto parentPlace = AffineTransform::translation(10.f, 0.f);

    scene.draw = [&](ShapeBatch& batch)
    {
        if (auto parent = batch.retain({1, 1}, parentPlace))
        {
            ++parentRuns;
            batch.fillRect({0.f, 0.f, 20.f, 20.f}, red);

            if (auto child =
                    batch.retain({1, 1}, AffineTransform::translation(0.f, 40.f)))
            {
                ++childRuns;
                batch.fillRect({0.f, 0.f, 20.f, 20.f}, blue);
            }

            batch.fillRect({5.f, 30.f, 10.f, 20.f}, green);
        }
    };

    auto image = scene.frame();

    check(scene.shapes->getRetainedCount() == 2, "the child is its own block");
    check(isColour(image.at(20, 10), red));
    check(isColour(image.at(14, 55), blue));
    check(isColour(image.at(20, 45), green), "drawn after the child, so over it");

    parentPlace = AffineTransform::translation(60.f, 0.f);
    image = scene.frame();

    check(parentRuns == 1 && childRuns == 1);
    check(scene.stats.visited == 2, "the child is kept with its parent");
    check(scene.stats.transformsChanged == 2);
    check(isColour(image.at(70, 10), red));
    check(isColour(image.at(64, 55), blue), "and moved with it");
    check(isColour(image.at(14, 55), black));
    check(scene.shapes->getRetainedCount() == 2);
};

auto tAtlasGrowth = test("RetainedShapes/aRectSurvivesTheAtlasGrowing") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    auto runs = 0;

    scene.draw = [&](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}))
        {
            ++runs;
            batch.fillRect({10.f, 10.f, 30.f, 20.f}, red, 4.f);
        }
    };

    auto before = scene.frame();
    auto generation = scene.atlas.generation();

    for (auto attempt = 0; attempt < 8 && scene.atlas.generation() == generation;
         ++attempt)
        scene.atlas.allocate(200 * (attempt + 1), 200 * (attempt + 1));

    check(scene.atlas.generation() != generation, "the atlas did grow");

    auto after = scene.frame();

    check(runs == 1, "a block with no mask has nothing the atlas can move");
    check(sameImage(before, after));
};

auto tMatchesImmediate =
    test("RetainedShapes/retainedMatchesImmediatePixelForPixel") = []
{
    if (!hasDevice())
        return;

    auto immediate = Scene {};
    immediate.draw = [](ShapeBatch& batch) { drawEverything(batch); };

    auto retainedScene = Scene {};
    retainedScene.draw = [](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}))
            drawEverything(batch);
    };

    auto expected = immediate.frame();

    check(sameImage(expected, retainedScene.frame()), "when recorded");
    check(sameImage(expected, retainedScene.frame()), "and when drawn again");
};

auto tTranslatedMatchesImmediate =
    test("RetainedShapes/aWholeTranslationMatchesImmediateShapesMovedByIt") = []
{
    if (!hasDevice())
        return;

    auto immediate = Scene {};
    immediate.draw = [](ShapeBatch& batch)
    {
        batch.fillRect({30.f, 20.f, 30.f, 20.f}, red, 5.f);
        batch.drawLine({30.f, 60.f}, {80.f, 45.f}, blue, 2.f);
    };

    auto retainedScene = Scene {};
    retainedScene.draw = [](ShapeBatch& batch)
    {
        if (auto block =
                batch.retain({1, 1}, AffineTransform::translation(20.f, 10.f)))
        {
            batch.fillRect({10.f, 10.f, 30.f, 20.f}, red, 5.f);
            batch.drawLine({10.f, 50.f}, {60.f, 35.f}, blue, 2.f);
        }
    };

    check(sameImage(immediate.frame(), retainedScene.frame()));
};

auto tZoomKeepsEdges = test("RetainedShapes/aZoomedViewKeepsAOnePixelEdge") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    scene.draw = [](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}))
            batch.fillRect({5.f, 5.f, 10.f, 10.f}, red);
    };

    scene.view = AffineTransform::scaling(4.f, 4.f);
    auto image = scene.frame();

    // Scaled by four the rect spans 20 to 60, and its edge is still one pixel
    // of ramp rather than four.
    check(isColour(image.at(40, 40), red));
    check(isColour(image.at(21, 40), red));
    check(isColour(image.at(18, 40), black));

    // Shrunk to a quarter, a rect two device pixels wide still draws: the quad
    // grows in the vertex stage to keep a pixel of ramp round it.
    scene.view = AffineTransform::scaling(0.25f, 0.25f);
    scene.draw = [](ShapeBatch& batch)
    {
        if (auto block = batch.retain({2, 1}))
            batch.fillRect({40.f, 40.f, 8.f, 8.f}, red);
    };

    image = scene.frame();
    check(image.at(11, 11).r > 0.5f);
};

auto tInvalidate = test("RetainedShapes/invalidateAllRecordsEveryBlockAgain") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    auto runs = 0;

    scene.draw = [&](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}))
        {
            ++runs;
            batch.fillRect({10.f, 10.f, 20.f, 20.f}, red);
        }
    };

    scene.frame();
    scene.frame();
    check(runs == 1);

    scene.shapes->invalidateAll();
    scene.frame();
    check(runs == 2);
    check(scene.stats.instancesChanged == 0, "and uploads nothing it already had");
};

// Stretched four times across and to a quarter down, a thin rect has the edge
// it would have drawn stretched by hand: the ramp is a device pixel across its
// narrow way, not across the average of the two.
auto tStretchedEdge =
    test("RetainedShapes/aStretchedViewSmoothsAsTheStretchedShapeDoes") = []
{
    if (!hasDevice())
        return;

    auto byHand = Scene {};
    byHand.draw = [](ShapeBatch& batch)
    { batch.fillRect({20.f, 25.1f, 80.f, 0.3f}, red); };

    auto stretched = Scene {};
    stretched.view = AffineTransform::scaling(4.f, 0.25f);
    stretched.draw = [](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}))
            batch.fillRect({5.f, 100.4f, 20.f, 1.2f}, red);
    };

    auto expected = byHand.frame().at(60, 25).r;
    auto actual = stretched.frame().at(60, 25).r;

    check(expected > 0.2f && expected < 0.8f, "a fraction of a pixel's coverage");
    check(std::abs(actual - expected) < 0.05f);
};

// Far zoomed out, a rect a tenth of a pixel across is drawn at the minimum size
// it asked for, about its own centre, and one with no minimum is not; and a
// minimum a shape already exceeds changes none of its pixels.
auto tMinimumSize = test("RetainedShapes/aMinimumSizeKeepsATinyShapeOnScreen") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {};
    scene.view = AffineTransform::scaling(0.01f, 0.01f);
    scene.draw = [](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}))
        {
            batch.setMinimumSize(4.f);
            batch.fillRect({3995.f, 3995.f, 10.f, 10.f}, red);
            batch.setMinimumSize(0.f);
            batch.fillRect({7995.f, 3995.f, 10.f, 10.f}, red);
        }

        batch.setMinimumSize(4.f);
        batch.drawLine({5000.f, 6000.f}, {9000.f, 6000.f}, green, 5.f);
    };

    for (auto frame = 0; frame < 2; ++frame)
    {
        auto image = scene.frame();

        check(isColour(image.at(39, 39), red), "4 points about its centre");
        check(isColour(image.at(41, 41), red));
        check(isColour(image.at(37, 40), black), "and no more");
        check(image.at(80, 40).r < 0.2f, "a tenth of a pixel without one");
        check(isColour(image.at(70, 60), green), "an immediate line is thickened");
    }

    check(scene.stats.recorded == 0, "kept by the block that recorded it");

    auto plain = Scene {};
    plain.draw = [](ShapeBatch& batch) { drawEverything(batch); };

    auto floored = Scene {};
    floored.draw = [](ShapeBatch& batch)
    {
        batch.setMinimumSize(1.f);
        drawEverything(batch);
    };

    check(sameImage(plain.frame(), floored.frame()));
};

// The retained path inside a GPUComponent: rendered into the component's own
// texture, of its format, kept from one render to the next, and composited
// where the component sits.
struct RetainedComponent final : GPUComponent
{
    void render(GPU::Frame& frame) override
    {
        auto size = frame.logicalSize();
        auto scale = frame.backingScale();
        auto pass = frame.beginPass({black});

        if (!shapes)
            shapes.emplace(atlas,
                           ramps,
                           size,
                           scale,
                           sampleCount(),
                           GPU::pixelFormatFor(frame.drawableFormat()));

        shapes->setLogicalSize(size);
        shapes->setPixelScale(scale);
        shapes->begin(pass);
        draw(*shapes);
        shapes->end();

        stats = shapes->getRetainStats();
    }

    std::function<void(ShapeBatch&)> draw = [](ShapeBatch&) {};
    RetainStats stats;

    CoverageAtlas atlas;
    GradientRamps ramps;
    std::optional<ShapeBatch> shapes;
};

auto tInsideAComponent = test("RetainedShapes/retainedInsideAGPUComponent") = []
{
    if (!hasDevice())
        return;

    auto root = Component {};
    auto host = ComponentHost {};
    settle(host, root, 100.f);
    host.setAnimationClockEnabled(false);

    auto gpu = RetainedComponent {};
    root.addAndMakeVisible(gpu);
    gpu.setBounds({20.f, 20.f, 60.f, 40.f});

    auto runs = 0;
    auto placement = AffineTransform {};

    gpu.draw = [&](ShapeBatch& batch)
    {
        if (auto block = batch.retain({1, 1}, placement))
        {
            ++runs;
            batch.fillRect({10.f, 10.f, 20.f, 10.f}, red);
        }

        batch.fillRect({40.f, 25.f, 10.f, 10.f}, green);
    };

    auto first = host.renderToImage(1.f);
    check(runs == 1);
    check(gpu.stats.recorded == 1);
    check(isColour(first.at(40, 35), red), "the block, at the component's corner");
    check(isColour(first.at(65, 50), green), "and the immediate shape");
    check(isColour(first.at(25, 25), black), "on the component's own clear");
    check(isColour(first.at(10, 10), Color::white()), "inside its bounds only");

    placement = AffineTransform::translation(0.f, 15.f);
    gpu.repaint();
    auto moved = host.renderToImage(1.f);

    check(gpu.getRenderCount() == 2);
    check(runs == 1, "a move is a transform, not a recording");
    check(gpu.stats.recorded == 0);
    check(gpu.stats.instancesChanged == 0);
    check(gpu.stats.retainedDraws == 1);
    check(isColour(moved.at(40, 35), black));
    check(isColour(moved.at(40, 50), red));

    gpu.setBounds({30.f, 20.f, 60.f, 40.f});
    gpu.repaint();
    auto shifted = host.renderToImage(1.f);

    check(isColour(shifted.at(50, 50), red), "and moves with the component");
    check(isColour(shifted.at(75, 50), green));
};
} // namespace RetainedShapeTests
