#include "Common.h"

#include <eacp/TestSupport/Pixels.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <cmath>

// Where a path's mask lands on the screen when the component drawing it sits a
// fraction of a pixel off the grid -- which is everywhere, in a layout made of
// fractions of its parent.
//
// A mask is coverage per device pixel, sampled texel for texel. Rasterized on
// the component's own pixel grid and drawn at its fractional position, it is
// half a pixel out against the rects and text beside it, and the pixels it
// straddles each read whichever texel they are nearest: a row of the edge
// doubled here, dropped there. So it is rasterized on the screen's grid
// instead, at the phase its owner sits at, and its quad lands on whole pixels.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;
using namespace eacp::Testing;

namespace MaskPlacementTests
{
namespace
{
// A rect, as a mask, whose edges fall on whole device pixels of the screen
// wherever the component sits -- so the only coverage that is not all or nothing
// is coverage drawn off the grid.
struct GridRect final : Component
{
    GridRect() { shape.setBacking(PathShape::Backing::Mask); }

    void resized() override
    {
        auto corner = getBounds();
        auto left = std::ceil(corner.x * scale) + 3.f;
        auto top = std::ceil(corner.y * scale) + 2.f;

        auto path = GPUWidgets::Path {};
        path.addRect({left / scale - corner.x,
                      top / scale - corner.y,
                      20.f / scale,
                      12.f / scale});

        shape.setPath(path);
    }

    void paint(UI::Graphics& g) override
    {
        g.setColour(red);
        g.fillPath(shape);
    }

    PathShape shape {*this};
    float scale = 1.f;
};

// A rect a fraction of a pixel off the grid in its own points, drawn twice
// side by side: once as a mask, and once as the plain rect the quad renderer
// fills -- which is placed at its fractional position exactly.
struct MaskBesideRect final : Component
{
    MaskBesideRect()
    {
        auto path = GPUWidgets::Path {};
        path.addRect(area);

        shape.setBacking(PathShape::Backing::Mask);
        shape.setPath(path);
    }

    void paint(UI::Graphics& g) override
    {
        g.setColour(red);

        if (asMask)
            g.fillPath(shape);
        else
            g.fillRect(area);
    }

    Rect area {2.2f, 1.7f, 13.35f, 7.45f};
    PathShape shape {*this};
    bool asMask = true;
};

template <typename Child>
struct Placed final : Component
{
    Placed() { addAndMakeVisible(child); }

    void resized() override { child.setBounds(where); }

    Rect where;
    Child child;
};

template <typename Child>
struct PlacedHost
{
    PlacedHost(Rect where, float scaleToUse, Color background = Color::transparent())
        : scale(scaleToUse)
        , host(HostOptions {.background = background})
    {
        host.root.where = where;

        // Whole pixels at every scale tested, or the frame is stretched onto
        // the image and nothing in it is crisp.
        host.setBounds({0.f, 0.f, 80.f, 48.f});
        host.resized();
    }

    eacp::Graphics::Image render() { return host.renderToImage(scale); }

    void moveTo(Point corner)
    {
        host.root.where.x = corner.x;
        host.root.where.y = corner.y;
        host.root.resized();
    }

    float scale = 1.f;
    HostFor<Placed<Child>> host;
};

int partialPixels(const eacp::Graphics::Image& image)
{
    return countPixels(image,
                       [](const eacp::Graphics::Color& c)
                       { return c.a > 0.1f && c.a < 0.9f; });
}

int opaquePixels(const eacp::Graphics::Image& image)
{
    return countPixels(image,
                       [](const eacp::Graphics::Color& c) { return c.a >= 0.9f; });
}
} // namespace

// Edges on whole pixels of the screen are drawn as whole pixels, wherever the
// component is -- at phases the mask's eighths hit exactly, so there is no
// residue to blur them by.
auto tGridEdgesStayCrisp =
    test("MaskPlacement/aMaskWhoseEdgesAreOnTheScreenGridIsCrisp") = []
{
    if (!hasDevice())
        return;

    struct Case
    {
        float scale;
        Rect where;
    };

    for (auto [scale, where]: {Case {1.f, {10.f, 5.f, 40.f, 30.f}},
                               Case {2.f, {10.25f, 5.75f, 40.f, 30.f}},
                               Case {1.25f, {10.3f, 5.5f, 40.f, 30.f}},
                               Case {1.5f, {7.25f, 3.75f, 40.f, 30.f}}})
    {
        auto fixture = PlacedHost<GridRect> {where, scale};
        fixture.host.root.child.scale = scale;
        fixture.host.root.child.resized();

        auto image = fixture.render();

        auto partial = partialPixels(image);
        auto opaque = opaquePixels(image);

        check(partial == 0,
              Strings::format("{} soft pixels at scale {}", partial, scale));
        check(opaque == 20 * 12,
              Strings::format("{} whole pixels at scale {}", opaque, scale));
    }
};

// The largest difference along the row and the column through the middle of
// the rect, which cross its four edges and none of its corners: a corner is
// where the two renderers' antialiasing legitimately differs, an edge is where
// they have to agree.
int edgeDifference(const eacp::Graphics::Image& a,
                   const eacp::Graphics::Image& b,
                   const Rect& surfaceRect,
                   float scale)
{
    auto middleX = (int) ((surfaceRect.x + surfaceRect.w * 0.5f) * scale);
    auto middleY = (int) ((surfaceRect.y + surfaceRect.h * 0.5f) * scale);
    auto largest = 0;

    auto compare = [&](int x, int y)
    {
        auto p = a.at(x, y);
        auto q = b.at(x, y);

        for (auto difference: {p.r - q.r, p.g - q.g, p.b - q.b})
            largest =
                std::max(largest, (int) std::lround(std::abs(difference) * 255.f));
    };

    for (auto x = 0; x < a.width(); ++x)
        compare(x, middleY);

    for (auto y = 0; y < a.height(); ++y)
        compare(middleX, y);

    return largest;
}

// The symptom as it was seen: a masked path half a pixel out against the rect
// beside it. The two are drawn by different renderers with the same edges, so
// along those edges they agree to within the mask's phase step.
auto tMaskAgreesWithRect =
    test("MaskPlacement/aMaskLandsWhereTheSameRectIsFilled") = []
{
    if (!hasDevice())
        return;

    for (auto scale: {1.f, 1.25f, 1.5f, 2.f})
    {
        for (auto corner: {Point {10.3f, 5.6f}, Point {11.45f, 6.15f}})
        {
            auto where = Rect {corner.x, corner.y, 30.f, 20.f};

            // On white, so a difference is one of coverage: on transparent the
            // colour of a pixel next to nothing at all is anybody's guess.
            auto masked = PlacedHost<MaskBesideRect> {where, scale, Color::white()};
            auto filled = PlacedHost<MaskBesideRect> {where, scale, Color::white()};
            filled.host.root.child.asMask = false;

            auto area = masked.host.root.child.area;
            auto onSurface =
                Rect {corner.x + area.x, corner.y + area.y, area.w, area.h};

            auto difference =
                edgeDifference(masked.render(), filled.render(), onSurface, scale);

            // A sixteenth of a pixel of coverage, with room for rounding.
            check(difference <= 24,
                  Strings::format("{} apart at scale {} at ({}, {})",
                                  difference,
                                  scale,
                                  corner.x,
                                  corner.y));
        }
    }
};

// A move by less than a pixel changes nothing about the shape, and everything
// about which of the screen's pixels it covers: the mask is rasterized again,
// and lands as one rasterized fresh at the new place does.
auto tSubPixelMoveRasterizesAgain =
    test("MaskPlacement/aMaskMovedByAFractionOfAPixelIsRasterizedAgain") = []
{
    if (!hasDevice())
        return;

    auto moving = PlacedHost<MaskBesideRect> {{10.f, 5.f, 30.f, 20.f}, 2.f};
    moving.render();

    moving.moveTo({10.25f, 5.75f});
    auto moved = moving.render();

    auto fresh = PlacedHost<MaskBesideRect> {{10.25f, 5.75f, 30.f, 20.f}, 2.f};

    check(largestDifference(moved, fresh.render()) <= 2);
};

namespace
{
struct Twins final : Component
{
    Twins()
    {
        addAndMakeVisible(first);
        addAndMakeVisible(second);
    }

    void resized() override
    {
        first.setBounds({10.25f, 5.f, 30.f, 20.f});
        second.setBounds(secondAt);
    }

    Rect secondAt;
    MaskBesideRect first;
    MaskBesideRect second;
};
} // namespace

// Two copies of one shape still share a mask when they sit at the same phase,
// and not when they sit at different ones -- the same coverage would be off by
// the difference for one of them.
auto tSharingFollowsThePhase =
    test("MaskPlacement/identicalShapesShareAMaskOnlyAtTheSamePhase") = []
{
    if (!hasDevice())
        return;

    auto sharedWhen = [](Rect secondAt)
    {
        auto host =
            HostFor<Twins> {HostOptions {.background = Color::transparent()}};
        host.root.secondAt = secondAt;
        host.setBounds({0.f, 0.f, 120.f, 60.f});
        host.resized();

        (void) host.renderToImage(2.f);

        return host.getLastSharedMaskCount();
    };

    check(sharedWhen({50.25f, 5.f, 30.f, 20.f}) == 1, "a whole number of pixels on");
    check(sharedWhen({50.5f, 5.f, 30.f, 20.f}) == 0, "and half a pixel on");
};

// The phase is in eighths of a pixel, so that shapes a hair apart still share,
// and one that rounds up to a whole pixel is the next pixel's zero.
auto tPhaseIsInEighths = test("MaskPlacement/aPixelPhaseIsInEighths") = []
{
    auto phase = PathShape::pixelPhaseOf({10.3f, 5.5f}, 1.25f);

    check(isNear(phase.x, 0.875f, 1e-6f) && isNear(phase.y, 0.875f, 1e-6f));

    phase = PathShape::pixelPhaseOf({0.3f, 0.06f}, 1.f);

    check(phase.x == 0.25f && phase.y == 0.f);

    phase = PathShape::pixelPhaseOf({0.97f, -0.25f}, 1.f);

    check(phase.x == 0.f, "a whole pixel is no phase");
    check(phase.y == 0.75f, "and a negative position is measured the same way");
};
} // namespace MaskPlacementTests
