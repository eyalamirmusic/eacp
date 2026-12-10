#include <eacp/GPUWidgets/GPUWidgets.h>

#include <NanoTest/NanoTest.h>

#include <cmath>

// CoveragePathView end to end: the builder's path rasterized by the coverage
// kernel and painted through the mask, read back through the view's snapshot.
// Every colour is opaque, so the premultiplied read-back is the identity, and
// every probed pixel is well inside or well outside a shape, where coverage is
// exactly 0 or 1. Self-skips without a GPU device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPUWidgets;

namespace
{
const auto coverageBackground = Graphics::Color {0.f, 0.f, 1.f, 1.f};
const auto coverageFill = Graphics::Color {1.f, 0.f, 0.f, 1.f};

bool isCoverageColor(const Graphics::Color& pixel, const Graphics::Color& expected)
{
    constexpr auto tolerance = 0.02f;

    return std::abs(pixel.r - expected.r) <= tolerance
           && std::abs(pixel.g - expected.g) <= tolerance
           && std::abs(pixel.b - expected.b) <= tolerance;
}

Path nestedSquares(const Graphics::Rect& bounds)
{
    auto path = Path {};
    path.addRect(
        {bounds.w * 0.125f, bounds.h * 0.125f, bounds.w * 0.75f, bounds.h * 0.75f});
    path.addRect(
        {bounds.w * 0.375f, bounds.h * 0.375f, bounds.w * 0.25f, bounds.h * 0.25f});
    return path;
}

struct CoverageViewFixture
{
    CoverageViewFixture()
    {
        view.setFillColor(coverageFill);
        view.setBackgroundColor(coverageBackground);
        view.setBounds({0.f, 0.f, 64.f, 64.f});
    }

    Graphics::Image render() { return view.renderToImage(1.f); }

    CoveragePathView view;
};
} // namespace

auto tCoverageViewFillsThePath = test("CoveragePathView/fillsInsideThePathOnly") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto fixture = CoverageViewFixture {};
    fixture.view.setPathBuilder(
        [](const Graphics::Rect&)
        {
            auto path = Path {};
            path.addRect({16.f, 16.f, 32.f, 32.f});
            return path;
        });

    auto image = fixture.render();

    if (!image.isValid())
        return;

    check(isCoverageColor(image.at(32, 32), coverageFill), "inside is the fill");
    check(isCoverageColor(image.at(4, 4), coverageBackground),
          "outside is the background");
};

auto tCoverageViewFillRule =
    test("CoveragePathView/evenOddHollowsNestedContours") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto fixture = CoverageViewFixture {};
    fixture.view.setPathBuilder(nestedSquares);

    auto nonZero = fixture.render();

    fixture.view.setFillRule(FillRule::EvenOdd);
    auto evenOdd = fixture.render();

    if (!nonZero.isValid() || !evenOdd.isValid())
        return;

    check(isCoverageColor(nonZero.at(32, 32), coverageFill),
          "non-zero fills the inner square");
    check(isCoverageColor(evenOdd.at(32, 32), coverageBackground),
          "even-odd leaves it hollow");
    check(isCoverageColor(evenOdd.at(14, 32), coverageFill),
          "but still fills the ring around it");
};

auto tCoverageViewRebuildsOnResize =
    test("CoveragePathView/rebuildsThePathWhenResized") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    auto fixture = CoverageViewFixture {};
    fixture.view.setPathBuilder(
        [](const Graphics::Rect& bounds)
        {
            auto path = Path {};
            path.addRect({bounds.w * 0.5f, 0.f, bounds.w * 0.5f, bounds.h});
            return path;
        });

    auto narrow = fixture.render();

    fixture.view.setBounds({0.f, 0.f, 128.f, 64.f});
    auto wide = fixture.render();

    if (!narrow.isValid() || !wide.isValid())
        return;

    check(isCoverageColor(narrow.at(48, 32), coverageFill),
          "the right half is filled at the first size");
    check(isCoverageColor(wide.at(48, 32), coverageBackground),
          "and the builder ran again for the second");
    check(isCoverageColor(wide.at(112, 32), coverageFill),
          "so the fill follows the new right half");
};
