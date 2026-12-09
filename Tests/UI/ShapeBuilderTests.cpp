#include "Common.h"

#include <NanoTest/NanoTest.h>

#include <cmath>

// ShapeBuilder: the instances each ShapeBatch call becomes, now that building
// them is its own type. The expected numbers are the ones ShapeBatch produced
// before the split -- the antialiasing margin, the grown quad, the fitted
// radii -- worked out by hand from that code, so a change to any of them shows
// here before it shows as a pixel. The one deliberate difference is the mask:
// an unmasked shape carries the sentinel instead of the atlas's opaque uv.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace ShapeBuilderTests
{
bool equal(const float (&actual)[2], float x, float y)
{
    return actual[0] == x && actual[1] == y;
}

bool equal(const float (&actual)[4], float x, float y, float z, float w)
{
    return actual[0] == x && actual[1] == y && actual[2] == z && actual[3] == w;
}

bool near(float a, float b)
{
    return std::abs(a - b) < 1e-5f;
}

bool isUnmasked(const ShapeInstance& instance)
{
    auto sentinel = ShapeBuilder::unmaskedUV();
    return equal(instance.mask, sentinel.x, sentinel.y, sentinel.w, sentinel.h);
}

auto tFillRect = test("ShapeBuilder/fillRectGrowsTheQuadByTheMargin") = []
{
    auto instances = Vector<ShapeInstance> {};
    ShapeBuilder {instances}.fillRect({10.f, 20.f, 30.f, 40.f}, red, 5.f);

    check(instances.size() == 1);

    auto& shape = instances[0];
    check(equal(shape.origin, 9.f, 19.f));
    check(equal(shape.edgeX, 32.f, 0.f));
    check(equal(shape.edgeY, 0.f, 42.f));
    check(equal(shape.halfSize, 15.f, 20.f));
    check(equal(shape.halfExtent, 16.f, 21.f));
    check(equal(shape.color, 1.f, 0.f, 0.f, 1.f));
    check(equal(shape.radii, 5.f, 5.f, 5.f, 5.f));
    check(equal(shape.borders, 0.f, 0.f, 0.f, 0.f));
    check(equal(shape.flags, 0.f, 0.f, 0.f, 0.f));
    check(shape.space[0] == 0.f, "slot 0, the identity");
    check(isUnmasked(shape));
};

auto tRadiiFitted = test("ShapeBuilder/radiiAreFittedToTheBox") = []
{
    auto instances = Vector<ShapeInstance> {};
    ShapeBuilder {instances}.fillRect({0.f, 0.f, 10.f, 40.f}, red, 50.f);

    check(equal(instances[0].radii, 5.f, 5.f, 5.f, 5.f));
};

auto tDrawRect = test("ShapeBuilder/drawRectIsABorder") = []
{
    auto instances = Vector<ShapeInstance> {};
    auto builder = ShapeBuilder {instances};

    builder.drawRect({0.f, 0.f, 20.f, 20.f}, red, 2.f, 3.f);
    builder.drawRect({0.f, 0.f, 20.f, 20.f}, red, 0.f);
    builder.drawRect({0.f, 0.f, 4.f, 4.f}, red, 3.f);

    check(instances.size() == 2, "a border of no width draws nothing");
    check(equal(instances[0].borders, 2.f, 2.f, 2.f, 2.f));
    check(instances[0].flags[2] == 1.f);

    check(equal(instances[1].borders, 0.f, 0.f, 0.f, 0.f),
          "widths that meet across the box draw it as a fill");
    check(instances[1].flags[2] == 0.f);
};

auto tDrawLine = test("ShapeBuilder/drawLineIsABoxAlongTheLine") = []
{
    auto instances = Vector<ShapeInstance> {};
    ShapeBuilder {instances}.drawLine({0.f, 0.f}, {10.f, 0.f}, red, 2.f);

    auto& shape = instances[0];
    check(equal(shape.origin, -1.f, -2.f));
    check(equal(shape.edgeX, 12.f, 0.f));
    check(equal(shape.edgeY, 0.f, 4.f));
    check(equal(shape.halfSize, 5.f, 1.f));
    check(equal(shape.halfExtent, 6.f, 2.f));
    check(equal(shape.radii, 1.f, 1.f, 1.f, 1.f), "round caps");
};

auto tFillShadow = test("ShapeBuilder/fillShadowReachesAsFarAsItsBlur") = []
{
    auto instances = Vector<ShapeInstance> {};
    auto shadow = ShadowShape {{0.f, 0.f, 100.f, 50.f}, 0.f, {0.f, 4.f}, 10.f};

    ShapeBuilder {instances}.fillShadow(shadow, red);

    auto& shape = instances[0];
    check(equal(shape.origin, -11.f, -7.f));
    check(equal(shape.edgeX, 122.f, 0.f));
    check(equal(shape.edgeY, 0.f, 72.f));
    check(equal(shape.halfSize, 50.f, 25.f));
    check(equal(shape.halfExtent, 61.f, 36.f));
    check(near(shape.flags[0], 0.05f));
    check(shape.flags[1] == 1.f);
    check(shape.caster[1] == -4.f && shape.caster[3] == 0.f);
    check(isUnmasked(shape));
};

auto tFillMask = test("ShapeBuilder/fillMaskKeepsItsUVAndTakesNoMargin") = []
{
    auto instances = Vector<ShapeInstance> {};
    ShapeBuilder {instances}.fillMask(
        {4.f, 6.f, 20.f, 10.f}, red, {0.25f, 0.5f, 0.125f, 0.0625f});

    auto& shape = instances[0];
    check(equal(shape.origin, 4.f, 6.f));
    check(equal(shape.edgeX, 20.f, 0.f));
    check(equal(shape.edgeY, 0.f, 10.f));
    check(equal(shape.halfExtent, 10.f, 5.f));
    check(equal(shape.halfSize, 11.f, 6.f));
    check(equal(shape.mask, 0.25f, 0.5f, 0.125f, 0.0625f));
};

auto tInvisible = test("ShapeBuilder/invisibleShapesAreSkipped") = []
{
    auto instances = Vector<ShapeInstance> {};
    auto builder = ShapeBuilder {instances};

    builder.fillRect({0.f, 0.f, 0.f, 10.f}, red);
    builder.fillRect({0.f, 0.f, 10.f, 10.f}, {1.f, 0.f, 0.f, 0.f});
    builder.drawLine({1.f, 1.f}, {1.f, 1.f}, red);

    check(instances.empty());
};

auto tTransformSlot = test("ShapeBuilder/everyShapeCarriesItsTransformSlot") = []
{
    auto instances = Vector<ShapeInstance> {};
    auto builder = ShapeBuilder {instances, 3};

    builder.fillRect({0.f, 0.f, 10.f, 10.f}, red);
    builder.drawLine({0.f, 0.f}, {5.f, 5.f}, red);
    builder.fillMask({0.f, 0.f, 4.f, 4.f}, red, {0.f, 0.f, 0.1f, 0.1f});

    for (auto& shape: instances)
        check(shape.space[0] == 3.f);
};
} // namespace ShapeBuilderTests
