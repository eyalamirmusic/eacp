#include "Common.h"

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <cmath>
#include <functional>

// A fill under a clip rectangle that does not start at the origin: the case a
// letterboxed SVG hits, where every clip in the document is moved down by the
// letterbox and the shapes under it are cut by a rectangle rather than a mask.
//
// And below those, what a clip that is not a rectangle cuts: text as well as
// fills, a shaped clip inside another, and a rounded rect.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace
{
bool isNear(float a, float b, float tolerance = 0.02f)
{
    return std::abs(a - b) <= tolerance;
}

bool isColour(const Color& actual, const Color& expected)
{
    return isNear(actual.r, expected.r) && isNear(actual.g, expected.g)
           && isNear(actual.b, expected.b) && actual.a > 0.9f;
}

struct ClippedFills final : Component
{
    // From resized() rather than paint(): a path set while painting is
    // rasterized for the frame after, and this test renders one.
    void resized() override
    {
        auto path = GPUWidgets::Path {};
        path.addRect({150.f, 51.43f, 150.f, 47.14f});
        shape.setBacking(PathShape::Backing::Mask);
        shape.setPath(path);
    }

    void paint(UI::Graphics& g) override
    {
        {
            auto scope = UI::Graphics::ScopedState {g};
            g.reduceClipRegion({0.f, 51.43f, 150.f, 45.9f});
            g.setColour(red);
            g.fillRect({0.f, 51.43f, 150.f, 47.14f});
        }

        {
            auto scope = UI::Graphics::ScopedState {g};
            g.reduceClipRegion({150.f, 51.43f, 150.f, 45.9f});
            g.setColour(blue);
            g.fillPath(shape);
        }
    }

    PathShape shape {*this};
};

struct Overhang final : Component
{
    void paint(UI::Graphics& g) override
    {
        g.setColour(red);
        g.fillRect({-20.f, 0.f, getWidth() + 40.f, getHeight()});
    }
};

struct OverhangParent final : Component
{
    OverhangParent() { addAndMakeVisible(child); }

    void resized() override { child.setBounds({100.f, 50.f, 100.f, 50.f}); }

    Overhang child;
};
} // namespace

auto tClippedFills = test("ClippedFill/aFillUnderAClipAwayFromTheOriginDraws") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto host = ComponentHost {};
    auto fills = ClippedFills {};

    host.setBackgroundColour({0.f, 0.f, 0.f, 0.f});
    host.setBounds({0.f, 0.f, 300.f, 150.f});
    host.resized();
    host.setRootComponent(fills);

    for (auto scale: {host.backingScale(), 1.f})
    {
        auto image = host.renderToImage(scale);
        auto at = [&](float x, float y)
        { return image.at((int) (x * scale), (int) (y * scale)); };

        check(isColour(at(75.f, 75.f), red), "a rect fill under the moved clip");
        check(isColour(at(225.f, 75.f), blue), "a mask fill under the moved clip");
        check(at(75.f, 30.f).a < 0.1f, "and nothing above the clip");
        check(at(225.f, 30.f).a < 0.1f);
    }
};

auto tUnclipped = test("ClippedFill/anUnclippedComponentPaintsPastItsBounds") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto host = ComponentHost {};
    auto parent = OverhangParent {};

    host.setBackgroundColour({0.f, 0.f, 0.f, 0.f});
    host.setBounds({0.f, 0.f, 300.f, 150.f});
    host.resized();
    host.setRootComponent(parent);
    parent.setBounds({0.f, 0.f, 300.f, 150.f});

    auto at = [](const auto& image, float x, float y)
    { return image.at((int) x, (int) y); };

    auto clipped = host.renderToImage(1.f);

    check(isColour(at(clipped, 150.f, 75.f), red));
    check(at(clipped, 90.f, 75.f).a < 0.1f, "cut at its bounds by default");

    parent.child.setPaintingIsUnclipped(true);
    auto unclipped = host.renderToImage(1.f);

    check(isColour(at(unclipped, 90.f, 75.f), red), "past its left edge");
    check(isColour(at(unclipped, 210.f, 75.f), red), "and its right");
    check(at(unclipped, 150.f, 30.f).a < 0.1f, "and nowhere it did not paint");
};

namespace ShapedClipTests
{
constexpr auto sceneWidth = 300;
constexpr auto sceneHeight = 150;

// Two circles overlapping in the middle of the scene.
const auto leftCircle = Rect {40.f, 10.f, 130.f, 130.f};
const auto rightCircle = Rect {130.f, 10.f, 130.f, 130.f};

struct ClipScene final : Component
{
    // From resized() rather than paint(), as ClippedFills does: a path set while
    // painting is rasterized for the frame after.
    void resized() override
    {
        setCircle(left, leftCircle);
        setCircle(right, rightCircle);
    }

    void paint(UI::Graphics& g) override { draw(g, *this); }

    static void setCircle(PathShape& shape, const Rect& bounds)
    {
        auto path = GPUWidgets::Path {};
        path.addEllipse(bounds);
        shape.setBacking(PathShape::Backing::Mask);
        shape.setPath(path);
    }

    std::function<void(UI::Graphics&, ClipScene&)> draw = [](auto&, auto&) {};

    PathShape left {*this};
    PathShape right {*this};
};

eacp::Graphics::Image
    renderScene(std::function<void(UI::Graphics&, ClipScene&)> draw)
{
    auto scene = ClipScene {};
    scene.draw = std::move(draw);

    auto host = ComponentHost {};

    host.setBackgroundColour({0.f, 0.f, 0.f, 0.f});
    host.setBounds({0.f, 0.f, (float) sceneWidth, (float) sceneHeight});
    host.resized();
    host.setRootComponent(scene);

    return host.renderToImage(1.f);
}

// Rows of capitals across the whole scene, so that wherever a clip is there is
// ink on both sides of its edge.
void drawInk(UI::Graphics& g)
{
    g.setColour(red);
    g.setFontSize(40.f);

    for (auto baseline: {45.f, 85.f, 125.f})
        g.drawText("MMMMMMMMMM", {0.f, baseline});
}

void fillScene(UI::Graphics& g)
{
    g.setColour(red);
    g.fillRect({0.f, 0.f, (float) sceneWidth, (float) sceneHeight});
}

// Signed distance from a pixel's centre to a region's edge: negative inside.
using Distance = std::function<float(float x, float y)>;

float circleDistance(const Rect& circle, float x, float y)
{
    auto radius = circle.w * 0.5f;
    auto centre = circle.center();

    return std::hypot(x - centre.x, y - centre.y) - radius;
}

float roundedDistance(const Rect& box, float radius, float x, float y)
{
    auto centre = box.center();
    auto qx = std::abs(x - centre.x) - (box.w * 0.5f - radius);
    auto qy = std::abs(y - centre.y) - (box.h * 0.5f - radius);

    auto outside = std::hypot(std::max(qx, 0.f), std::max(qy, 0.f));
    auto inside = std::min(0.f, std::max(qx, qy));

    return outside + inside - radius;
}

float rectDistance(const Rect& box, float x, float y)
{
    return std::max(std::abs(x - box.center().x) - box.w * 0.5f,
                    std::abs(y - box.center().y) - box.h * 0.5f);
}

struct Comparison
{
    // Pixels the reference inked and the region leaves out: what makes the
    // comparison mean anything.
    int inkOutside = 0;
    int inkInside = 0;

    // What the clipped render got wrong.
    int leakedOutside = 0;
    int changedInside = 0;
};

// Every pixel more than `margin` from the region's edge: outside it the clipped
// render has nothing, inside it the clipped render is the reference.
Comparison compareUnderClip(const eacp::Graphics::Image& clipped,
                            const eacp::Graphics::Image& reference,
                            const Distance& distance,
                            float margin = 1.5f)
{
    auto result = Comparison {};

    for (auto y = 0; y < sceneHeight; ++y)
    {
        for (auto x = 0; x < sceneWidth; ++x)
        {
            auto d = distance((float) x + 0.5f, (float) y + 0.5f);
            auto inked = reference.at(x, y).a > 0.5f;

            if (d > margin)
            {
                result.inkOutside += inked ? 1 : 0;
                result.leakedOutside += clipped.at(x, y).a > 0.02f ? 1 : 0;
            }
            else if (d < -margin)
            {
                auto change = std::abs(clipped.at(x, y).a - reference.at(x, y).a);

                result.inkInside += inked ? 1 : 0;
                result.changedInside += change > 0.02f ? 1 : 0;
            }
        }
    }

    return result;
}

void expectCutTo(const Comparison& comparison)
{
    check(comparison.inkOutside > 100, "the reference has ink outside the clip");
    check(comparison.inkInside > 100, "and inside it");
    check(comparison.leakedOutside == 0, "none of it survives outside");
    check(comparison.changedInside == 0, "and inside it is untouched");
}

bool identical(const eacp::Graphics::Image& a, const eacp::Graphics::Image& b)
{
    for (auto y = 0; y < sceneHeight; ++y)
    {
        for (auto x = 0; x < sceneWidth; ++x)
        {
            auto p = a.at(x, y);
            auto q = b.at(x, y);

            if (p.r != q.r || p.g != q.g || p.b != q.b || p.a != q.a)
                return false;
        }
    }

    return true;
}

auto tTextUnderShape = test("ShapedClip/textOutsideAShapeClipIsCut") = []
{
    if (!hasDevice())
        return;

    auto reference = renderScene([](UI::Graphics& g, ClipScene&) { drawInk(g); });

    auto clipped = renderScene(
        [](UI::Graphics& g, ClipScene& scene)
        {
            g.reduceClipToShape(scene.left);
            drawInk(g);
        });

    // Inside the circle's bounds, which is all the text was cut by before: the
    // corners of that box are where a glyph used to survive.
    expectCutTo(compareUnderClip(clipped,
                                 reference,
                                 [](float x, float y)
                                 { return circleDistance(leftCircle, x, y); }));
};

auto tNestedShapes = test("ShapedClip/twoShapeClipsLeaveOnlyTheirIntersection") = []
{
    if (!hasDevice())
        return;

    auto both = [](float x, float y)
    {
        return std::max(circleDistance(leftCircle, x, y),
                        circleDistance(rightCircle, x, y));
    };

    auto underBoth = [](std::function<void(UI::Graphics&)> content)
    {
        return [content](UI::Graphics& g, ClipScene& scene)
        {
            g.reduceClipToShape(scene.left);
            g.reduceClipToShape(scene.right);
            content(g);
        };
    };

    auto filled = renderScene(underBoth(fillScene));

    check(filled.at(150, 75).a > 0.99f, "where the two overlap");
    check(filled.at(60, 75).a < 0.01f, "not in the left circle alone");
    check(filled.at(240, 75).a < 0.01f, "nor in the right alone");

    auto solid = renderScene([](UI::Graphics& g, ClipScene&) { fillScene(g); });
    expectCutTo(compareUnderClip(filled, solid, both));

    auto ink = renderScene([](UI::Graphics& g, ClipScene&) { drawInk(g); });
    expectCutTo(compareUnderClip(renderScene(underBoth(drawInk)), ink, both));
};

auto tNestedRestored = test("ShapedClip/restoringAnInnerShapeClipKeepsTheOuter") = []
{
    if (!hasDevice())
        return;

    auto image = renderScene(
        [](UI::Graphics& g, ClipScene& scene)
        {
            g.reduceClipToShape(scene.left);

            {
                auto scope = UI::Graphics::ScopedState {g};
                g.reduceClipToShape(scene.right);
            }

            fillScene(g);
        });

    check(image.at(60, 75).a > 0.99f, "the outer circle is all that cuts");
    check(image.at(240, 75).a < 0.01f);
};

const auto roundedBox = Rect {50.f, 25.f, 200.f, 100.f};
constexpr auto cornerRadius = 40.f;

float roundedBoxDistance(float x, float y)
{
    return roundedDistance(roundedBox, cornerRadius, x, y);
}

auto tRoundedFill = test("ShapedClip/aRoundedClipCutsAFillAtItsCorners") = []
{
    if (!hasDevice())
        return;

    auto clipped = renderScene(
        [](UI::Graphics& g, ClipScene&)
        {
            g.reduceClipRegion(roundedBox, CornerRadii::all(cornerRadius));
            fillScene(g);
        });

    check(clipped.at(53, 28).a < 0.01f, "the corner is cut away");
    check(clipped.at(51, 75).a > 0.99f, "the side is not");
    check(clipped.at(150, 75).a > 0.99f, "nor the middle");
    check(clipped.at(150, 20).a < 0.01f, "and the rect still cuts");

    auto solid = renderScene([](UI::Graphics& g, ClipScene&) { fillScene(g); });
    expectCutTo(compareUnderClip(clipped, solid, roundedBoxDistance));
};

auto tRoundedText = test("ShapedClip/aRoundedClipCutsTextAtItsCorners") = []
{
    if (!hasDevice())
        return;

    auto reference = renderScene([](UI::Graphics& g, ClipScene&) { drawInk(g); });

    auto clipped = renderScene(
        [](UI::Graphics& g, ClipScene&)
        {
            g.reduceClipRegion(roundedBox, CornerRadii::all(cornerRadius));
            drawInk(g);
        });

    expectCutTo(compareUnderClip(clipped, reference, roundedBoxDistance));

    // The corners are where it matters: ink the square box would have kept,
    // which is outside the rounded box and inside the square one.
    auto corner = [](float x, float y)
    { return std::min(roundedBoxDistance(x, y), -rectDistance(roundedBox, x, y)); };

    auto atCorners = compareUnderClip(clipped, reference, corner);

    check(atCorners.inkOutside > 20, "the square box would have kept ink there");
    check(atCorners.leakedOutside == 0, "and nothing survives in the corners");
};

auto tRoundedMeetsRect = test("ShapedClip/aRoundedClipIntersectsTheRectClip") = []
{
    if (!hasDevice())
        return;

    const auto half = Rect {0.f, 0.f, 150.f, 150.f};

    auto clipped = renderScene(
        [&](UI::Graphics& g, ClipScene& scene)
        {
            g.reduceClipRegion(half);
            g.reduceClipRegion(roundedBox, CornerRadii::all(cornerRadius));
            g.reduceClipToShape(scene.left);
            fillScene(g);
        });

    auto solid = renderScene([](UI::Graphics& g, ClipScene&) { fillScene(g); });

    expectCutTo(compareUnderClip(clipped,
                                 solid,
                                 [&](float x, float y)
                                 {
                                     return std::max(
                                         {rectDistance(half, x, y),
                                          roundedBoxDistance(x, y),
                                          circleDistance(leftCircle, x, y)});
                                 }));
};

auto tUnclippedText = test("ShapedClip/unclippedTextIsDrawnExactlyAsBefore") = []
{
    if (!hasDevice())
        return;

    auto plain = renderScene([](UI::Graphics& g, ClipScene&) { drawInk(g); });

    // A shaped clip that came and went before the text: the glyphs go back to
    // the program unclipped text always had. The fill is there to put the clip
    // on the renderers, and lies outside the circle's bounds, so the scissor
    // leaves nothing of it.
    auto after = renderScene(
        [](UI::Graphics& g, ClipScene& scene)
        {
            {
                auto scope = UI::Graphics::ScopedState {g};
                g.reduceClipToShape(scene.left);
                g.fillRect({0.f, 0.f, 2.f, 2.f});
            }

            drawInk(g);
        });

    // And a clip that cuts nothing, through the clipped program: it multiplies
    // by exactly one.
    auto uncut = renderScene(
        [](UI::Graphics& g, ClipScene&)
        {
            g.reduceClipRegion({-100.f, -100.f, 500.f, 350.f},
                               CornerRadii::all(20.f));
            drawInk(g);
        });

    check(identical(plain, after), "text after a clip is restored is unchanged");
    check(identical(plain, uncut), "and a clip that cuts nothing changes nothing");
};
} // namespace ShapedClipTests
