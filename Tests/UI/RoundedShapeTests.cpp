#include <eacp/Core/Maths/Maths.h>
#include <eacp/UI/UI.h>

#include <NanoTest/NanoTest.h>

#include <cmath>
#include <functional>

// A box rounded by a radius per corner, and its outline drawn a width per
// side: what a CSS box -- or a layout library rendering one -- asks of the
// shape batch, and still the one distance field every fill and border is.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace RoundedShapeTests
{
const auto ink = Color {0.f, 0.f, 0.f, 1.f};
const auto box = Rect {20.f, 20.f, 160.f, 160.f};

struct Painted final : Component
{
    void paint(UI::Graphics& g) override
    {
        g.setColour(ink);
        draw(g);
    }

    std::function<void(UI::Graphics&)> draw;
};

eacp::Graphics::Image renderPainted(std::function<void(UI::Graphics&)> draw)
{
    auto content = Painted {};
    content.draw = std::move(draw);

    auto host = ComponentHost {};

    host.setBackgroundColour({0.f, 0.f, 0.f, 0.f});
    host.setBounds({0.f, 0.f, 200.f, 200.f});
    host.resized();
    host.setRootComponent(content);

    return host.renderToImage(1.f);
}

bool sameAlpha(const eacp::Graphics::Image& a, const eacp::Graphics::Image& b)
{
    for (auto y = 0; y < 200; ++y)
        for (auto x = 0; x < 200; ++x)
            if (!Maths::nearlyEqual(a.at(x, y).a, b.at(x, y).a, 0.004f))
                return false;

    return true;
}

auto tEachCornerItsOwn = test("RoundedShape/eachCornerIsRoundedByItsOwnRadius") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto image = renderPainted([](UI::Graphics& g)
                               { g.fillRoundedRect(box, {60.f, 0.f, 30.f, 0.f}); });

    auto alphaAt = [&](int x, int y) { return image.at(x, y).a; };

    check(alphaAt(100, 100) > 0.99f, "filled in the middle");

    // Three points in from each corner, along its diagonal: cut away by a
    // radius, filled where the corner is square.
    check(alphaAt(23, 23) < 0.01f, "the top-left's 60 cuts its corner away");
    check(alphaAt(176, 23) > 0.99f, "the top-right is square");
    check(alphaAt(176, 176) < 0.01f, "the bottom-right's 30 cuts its corner");
    check(alphaAt(23, 176) > 0.99f, "the bottom-left is square");

    // Deep enough for 30 to have filled it again but not 60.
    check(alphaAt(32, 32) < 0.01f, "60 still cuts ten points in");
    check(alphaAt(168, 168) > 0.99f, "where 30 already fills");
};

auto tRadiiFit = test("RoundedShape/radiiTooLargeForTheBoxShrinkTogether") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    // Asking for 200 on a 160-point side would fold the field through
    // itself: fitted, the two halve and the box is a stadium end to end.
    auto asked = renderPainted(
        [](UI::Graphics& g) { g.fillRoundedRect(box, {200.f, 200.f, 0.f, 0.f}); });

    auto fitted = renderPainted([](UI::Graphics& g)
                                { g.fillRoundedRect(box, {80.f, 80.f, 0.f, 0.f}); });

    check(sameAlpha(asked, fitted), "drawn as the radii that fit");
};

auto tEachSideItsOwn = test("RoundedShape/eachSideOfABorderIsItsOwnWidth") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto image =
        renderPainted([](UI::Graphics& g)
                      { g.drawRect(box, BorderWidths {20.f, 2.f, 0.f, 8.f}); });

    auto alphaAt = [&](int x, int y) { return image.at(x, y).a; };

    check(alphaAt(30, 100) > 0.99f, "ten points into the 20-wide left side");
    check(alphaAt(100, 30) < 0.01f, "but not ten points into the 2-wide top");
    check(alphaAt(100, 21) > 0.99f, "which is there a point in");
    check(alphaAt(100, 23) < 0.01f, "and gone three in");
    check(alphaAt(178, 100) < 0.01f, "nothing along the right, whose width is 0");
    check(alphaAt(100, 175) > 0.99f, "five points into the 8-wide bottom");
    check(alphaAt(100, 170) < 0.01f, "and nothing ten in");
    check(alphaAt(100, 100) < 0.01f, "nor in the middle");
};

auto tBorderCornersFollow =
    test("RoundedShape/aBorderIsCutByEachCornerAndInsetFromEachSide") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto image = renderPainted(
        [](UI::Graphics& g)
        { g.drawRoundedRect(box, {40.f, 0.f, 0.f, 0.f}, {4.f, 4.f, 16.f, 4.f}); });

    auto alphaAt = [&](int x, int y) { return image.at(x, y).a; };

    check(alphaAt(23, 23) < 0.01f, "the rounded corner is cut outside the ring");
    check(alphaAt(177, 22) > 0.99f, "the square one is not");

    // Along the top-left's diagonal: the ring follows the arc, 4 wide, its
    // outer edge 40 - 40/sqrt(2) ~ 11.7 points in on each axis.
    check(alphaAt(33, 33) > 0.9f, "on the arc");
    check(alphaAt(40, 40) < 0.01f, "and inside it, past the ring");

    check(alphaAt(170, 100) > 0.99f, "ten into the 16-wide right side");
    check(alphaAt(100, 170) < 0.01f, "where the 4-wide bottom has ended");
};

auto tUniformUnchanged =
    test("RoundedShape/oneRadiusAndOneThicknessAreFourEqualOnes") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto uniform =
        renderPainted([](UI::Graphics& g) { g.drawRoundedRect(box, 12.f, 3.f); });

    auto perCorner = renderPainted(
        [](UI::Graphics& g)
        { g.drawRoundedRect(box, CornerRadii::all(12.f), BorderWidths::all(3.f)); });

    check(sameAlpha(uniform, perCorner), "the same outline either way");

    auto alphaAt = [&](int x, int y) { return uniform.at(x, y).a; };

    check(alphaAt(100, 21) > 0.99f, "inside the band");
    check(alphaAt(100, 24) < 0.01f, "and past it");
    check(alphaAt(20, 20) < 0.01f, "cut at the corner");

    // Concentric: the inner arc is 9, the outer 12, about the same centre, so
    // the ring is 3 wide along the diagonal too.
    auto centre = 20.f + 12.f;
    // The pixel whose centre is 10.5 out from it along the diagonal.
    auto onRing = static_cast<int>(std::floor(centre - 10.5f / std::sqrt(2.f)));
    check(alphaAt(onRing, onRing) > 0.9f, "the ring as wide round the corner");

    auto fillUniform =
        renderPainted([](UI::Graphics& g) { g.fillRoundedRect(box, 12.f); });

    auto fillPerCorner = renderPainted(
        [](UI::Graphics& g) { g.fillRoundedRect(box, CornerRadii::all(12.f)); });

    check(sameAlpha(fillUniform, fillPerCorner), "and the same fill");
};

auto tSwallowedBorderFills =
    test("RoundedShape/widthsThatMeetAcrossTheBoxFillIt") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto image = renderPainted(
        [](UI::Graphics& g)
        { g.drawRoundedRect(box, CornerRadii::all(10.f), {80.f, 0.f, 80.f, 0.f}); });

    auto fill = renderPainted([](UI::Graphics& g)
                              { g.fillRoundedRect(box, CornerRadii::all(10.f)); });

    check(image.at(100, 100).a > 0.99f, "no seam where the two sides meet");
    check(sameAlpha(image, fill), "the box itself");
};

// A corner whose two sides agree is the concentric circle a uniform border
// has, whatever the other sides are doing.
auto tEvenCornerConcentric =
    test("RoundedShape/aCornerWhoseSidesAgreeIsConcentric") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto image = renderPainted(
        [](UI::Graphics& g)
        { g.drawRoundedRect(box, CornerRadii::all(30.f), {6.f, 6.f, 20.f, 20.f}); });

    auto alphaAt = [&](int x, int y) { return image.at(x, y).a; };

    // Out from the top-left's centre along its diagonal: the ring runs from
    // 24 to 30 there, as it does on every side.
    auto centre = 20.f + 30.f;
    auto along = [&](float distance)
    { return static_cast<int>(std::floor(centre - distance / std::sqrt(2.f))); };

    check(alphaAt(along(27.f), along(27.f)) > 0.9f, "in the ring");
    check(alphaAt(along(21.f), along(21.f)) < 0.01f, "and inside its inner arc");
};

// Where they differ, CSS's ellipse: each axis loses the width across it. A
// 40 corner between a 30-wide left and a 4-wide top is 10 wide and 36 tall
// inside, centred at (60, 60) -- where the circle of the thinner side, 36
// across about (86, 60), would leave the ring far wider along the top.
auto tUnevenCornerElliptical =
    test("RoundedShape/aCornerWhoseSidesDifferIsAnEllipseInside") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto image = renderPainted(
        [](UI::Graphics& g)
        { g.drawRoundedRect(box, {40.f, 0.f, 0.f, 0.f}, {30.f, 4.f, 4.f, 4.f}); });

    auto alphaAt = [&](int x, int y) { return image.at(x, y).a; };

    check(alphaAt(35, 100) > 0.99f, "the 30-wide left side");
    check(alphaAt(100, 22) > 0.99f, "the 4-wide top");

    // Pixel centres either side of the ellipse, x / 10 and y / 36 from its
    // centre: (9.5, 26.5) is outside it, in the ring; (4.5, 24.5) is inside,
    // in the hole -- and outside the thinner side's circle, so ringed there.
    check(alphaAt(50, 33) > 0.9f, "the ring outside the ellipse");
    check(alphaAt(55, 35) < 0.05f, "the hole inside it");

    // Along the top, past the ellipse but within the circle's reach.
    check(alphaAt(65, 28) < 0.05f, "the top band is its own 4 wide");
};
} // namespace RoundedShapeTests
