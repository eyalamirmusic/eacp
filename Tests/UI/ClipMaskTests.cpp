#include "Common.h"

#include <eacp/UI/Render/ClipMask.h>

#include <NanoTest/NanoTest.h>

#include <cmath>

// The two uniforms a clip becomes, and the one case that has to come out right
// without anybody drawing anything.
//
// Every shape in the interface reads a clip, clipped or not: the fragment stage
// multiplies by one region unconditionally, so that a clipped shape and an
// unclipped one share a pipeline and go out in the same instanced draw. Which
// makes the *absence* of a clip a value rather than a branch -- a region of no
// size, which maps every fragment to the middle of itself and reads a texel that
// is opaque. If that encoding is wrong the interface does not lose its clipping,
// it loses everything, and it does so on the first frame of anything that never
// asked to be clipped at all.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

using GPUWidgets::ClipMaskRegion;
using GPUWidgets::ClipRoundedRect;
using GPUWidgets::packClipMask;

namespace
{
// What the shader does with the two of them, in plain arithmetic: where in the
// clip's own box a fragment lands, and whether that is inside it.
Point placeOf(const Array<float, 4>& region, Point position)
{
    return {(position.x - region[0]) * region[2],
            (position.y - region[1]) * region[3]};
}

bool isInside(Point place)
{
    return std::abs(place.x - 0.5f) <= 0.5f && std::abs(place.y - 0.5f) <= 0.5f;
}

const auto opaque = Rect {0.25f, 0.75f, 0.f, 0.f};
} // namespace

auto tNoClipReadsOne = test("ClipMask/noClipIsAValueRatherThanABranch") = []
{
    auto region = Array<float, 4> {};
    auto mask = Array<float, 4> {};

    packClipMask({}, opaque, region, mask);

    // Wherever the fragment is -- and these are the corners of a surface as well
    // as its middle -- it lands in the same place and that place is inside.
    for (auto point: {Point {0.f, 0.f}, Point {1920.f, 1080.f}, Point {-40.f, 12.f}})
    {
        check(isInside(placeOf(region, point)),
              "an unclipped fragment is never cut");
        check(placeOf(region, point).x == 0.f, "and reads one fixed texel");
    }

    // Which is the opaque one, since a zero-sized uv rect collapses to its own
    // origin however the place is interpolated.
    check(mask[0] == opaque.x);
    check(mask[1] == opaque.y);
    check(mask[2] == 0.f);
    check(mask[3] == 0.f);
};

auto tClipMapsItsOwnBox = test("ClipMask/aRegionMapsItsBoxOntoItsAtlasRect") = []
{
    auto region = Array<float, 4> {};
    auto mask = Array<float, 4> {};

    auto clip =
        ClipMaskRegion {{100.f, 200.f, 50.f, 20.f}, {0.5f, 0.25f, 0.1f, 0.05f}};

    packClipMask(clip, opaque, region, mask);

    check(isInside(placeOf(region, {100.f, 200.f})), "the first corner is inside");
    check(isInside(placeOf(region, {150.f, 220.f})), "and so is the last");
    check(!isInside(placeOf(region, {99.f, 205.f})), "a fragment left of it is not");
    check(!isInside(placeOf(region, {120.f, 221.f})), "nor one below it");

    auto middle = placeOf(region, {125.f, 210.f});

    check(middle.x == 0.5f && middle.y == 0.5f);

    // And the place is what indexes the atlas rect, so the middle of the region
    // reads the middle of the mask.
    check(mask[0] + middle.x * mask[2] == 0.55f);
    check(mask[1] + middle.y * mask[3] == 0.275f);
};

auto tEmptyRegion = test("ClipMask/aRegionOfNoSizeIsNoClip") = []
{
    // Which is what a caller holding a clip it could not place has: the two are
    // one value, so nothing downstream has to test for both.
    check(ClipMask {}.isEmpty());
    check(ClipMaskRegion {{10.f, 10.f, 0.f, 5.f}, {}}.isEmpty(), "no width");
    check(!ClipMaskRegion {{10.f, 10.f, 5.f, 5.f}, {}}.isEmpty());

    auto clip = ClipMask {};
    check(clip.add(ClipMaskRegion {{10.f, 10.f, 0.f, 5.f}, {}}));
    check(clip.isEmpty(), "adding nothing adds no slot");
};

auto tTwoMasks = test("ClipMask/twoMasksAreHeldAtOnceAndAThirdIsRefused") = []
{
    auto clip = ClipMask {};
    auto outer = ClipMaskRegion {{0.f, 0.f, 50.f, 50.f}, {0.f, 0.f, 0.1f, 0.1f}};
    auto inner = ClipMaskRegion {{20.f, 20.f, 50.f, 50.f}, {0.2f, 0.f, 0.1f, 0.1f}};
    auto third = ClipMaskRegion {{30.f, 30.f, 5.f, 5.f}, {0.4f, 0.f, 0.1f, 0.1f}};

    check(clip.add(outer));
    check(clip.add(inner));
    check(clip.getMaskCount() == 2, "a clip inside a clip keeps both");

    check(clip.add(outer), "one already held counts as added");
    check(clip.getMaskCount() == 2, "and takes no second slot");

    check(!clip.add(third), "a third has no slot");
    check(sameRect(clip.masks[0].region, outer.region), "the outer is kept");
    check(sameRect(clip.masks[1].region, inner.region));
};

auto tTwoRounded = test("ClipMask/roundedRectsHaveSlotsOfTheirOwn") = []
{
    auto clip = ClipMask {};
    auto mask = ClipMaskRegion {{0.f, 0.f, 50.f, 50.f}, {0.f, 0.f, 0.1f, 0.1f}};

    check(clip.add(mask));
    check(clip.add(ClipRoundedRect {{0.f, 0.f, 40.f, 40.f}, 8.f, 8.f, 8.f, 8.f}));
    check(clip.add(ClipRoundedRect {{5.f, 5.f, 30.f, 30.f}, 4.f, 4.f, 4.f, 4.f}));
    check(!clip.add(ClipRoundedRect {{6.f, 6.f, 3.f, 3.f}, 1.f, 1.f, 1.f, 1.f}));

    check(clip.getMaskCount() == 1);
    check(clip.getRoundedRectCount() == 2);
};

auto tTranslated =
    test("ClipMask/movingAClipMovesItsRegionsAndNotItsAtlasRects") = []
{
    auto clip = ClipMask {};
    clip.add(ClipMaskRegion {{10.f, 20.f, 30.f, 40.f}, {0.5f, 0.5f, 0.1f, 0.1f}});
    clip.add(ClipRoundedRect {{1.f, 2.f, 3.f, 4.f}, 1.f, 0.f, 0.f, 0.f});

    auto moved = clip.translated({100.f, 200.f});

    check(sameRect(moved.masks[0].region, {110.f, 220.f, 30.f, 40.f}));
    check(sameRect(moved.masks[0].uv, {0.5f, 0.5f, 0.1f, 0.1f}));
    check(sameRect(moved.roundedRects[0].rect, {101.f, 202.f, 3.f, 4.f}));
    check(moved.masks[1].isEmpty(), "an empty slot stays empty");

    check(!sameClipMask(clip, moved));
    check(sameClipMask(moved, clip.translated({100.f, 200.f})));
};

auto tRoundedClipRecorded =
    test("ClipMask/aRoundedClipNarrowsTheRectAndRecordsItsCorners") = []
{
    auto recorder = Recorder {{0.f, 0.f, 200.f, 200.f}};
    auto& g = recorder.g;

    g.translate(10.f, 10.f);
    g.reduceClipRegion({0.f, 0.f, 100.f, 120.f}, {100.f, 100.f, 0.f, 0.f});

    check(g.hasClipShape());
    check(sameRect(g.getClipBounds(), {0.f, 0.f, 100.f, 120.f}));

    g.fillRect({0.f, 0.f, 10.f, 10.f});

    const auto& clips = recorder.list.getClips();
    check(clips.size() == 1);

    const auto& rounded = clips.back().mask.roundedRects[0];

    check(sameRect(rounded.rect, {10.f, 10.f, 100.f, 120.f}), "in surface space");

    // Fitted as a fill's are: two corners of 100 along a side of 100 shrink to
    // half of it each.
    check(std::abs(rounded.topLeft - 50.f) < 0.001f);
    check(std::abs(rounded.topRight - 50.f) < 0.001f);
    check(rounded.bottomRight == 0.f);
};

auto tSquareRoundedIsRect = test("ClipMask/aRoundedClipWithNoRadiusIsARectClip") = []
{
    auto recorder = Recorder {{0.f, 0.f, 200.f, 200.f}};
    recorder.g.reduceClipRegion({10.f, 10.f, 50.f, 50.f}, CornerRadii {});

    check(!recorder.g.hasClipShape());
    check(sameRect(recorder.g.getClipBounds(), {10.f, 10.f, 50.f, 50.f}));
};

auto tThirdRounded = test("ClipMask/aThirdRoundedClipNarrowsOnlyTheRect") = []
{
    auto recorder = Recorder {{0.f, 0.f, 200.f, 200.f}};
    auto& g = recorder.g;

    g.reduceClipRegion({0.f, 0.f, 100.f, 100.f}, CornerRadii::all(10.f));
    g.reduceClipRegion({10.f, 10.f, 80.f, 80.f}, CornerRadii::all(10.f));

    {
        auto scope = UI::Graphics::ScopedState {g};
        g.reduceClipRegion({20.f, 20.f, 40.f, 40.f}, CornerRadii::all(5.f));

        check(sameRect(g.getClipBounds(), {20.f, 20.f, 40.f, 40.f}),
              "the rect still narrows");

        g.fillRect({0.f, 0.f, 10.f, 10.f});
    }

    g.fillRect({0.f, 0.f, 10.f, 10.f});

    const auto& clips = recorder.list.getClips();
    check(clips.size() == 2);

    const auto& inner = clips[0].mask;
    check(inner.getRoundedRectCount() == 2, "the outer two are kept");
    check(sameRect(inner.roundedRects[0].rect, {0.f, 0.f, 100.f, 100.f}));
    check(sameRect(inner.roundedRects[1].rect, {10.f, 10.f, 80.f, 80.f}));

    check(sameClipMask(clips[1].mask, inner), "and restored as they were");
    check(sameRect(clips[1].region, {10.f, 10.f, 80.f, 80.f}));
};
