#include <eacp/CameraView/CameraView.h>
#include <eacp/Core/Maths/Maths.h>
#include <NanoTest/NanoTest.h>

using namespace nano;
using namespace eacp;
using namespace eacp::Cameras;

namespace
{
constexpr auto areaTolerance = 0.001f;

bool rectEquals(const Graphics::Rect& rect, float x, float y, float w, float h)
{
    return Maths::nearlyEqual(rect.x, x, areaTolerance)
           && Maths::nearlyEqual(rect.y, y, areaTolerance)
           && Maths::nearlyEqual(rect.w, w, areaTolerance)
           && Maths::nearlyEqual(rect.h, h, areaTolerance);
}
} // namespace

// Stretch ignores aspect and fills the whole view.
auto tStretch = test("CameraView/computeImageAreaStretch") = []
{
    auto rect =
        CameraView::computeImageArea(100, 100, 200, 100, CameraView::Fit::Stretch);
    check(rectEquals(rect, 0, 0, 100, 100));
};

// A 2:1 image in a 1:1 view: Contain fills width and letterboxes top/bottom.
auto tContainWide = test("CameraView/computeImageAreaContainWide") = []
{
    auto rect =
        CameraView::computeImageArea(100, 100, 200, 100, CameraView::Fit::Contain);
    check(rectEquals(rect, 0, 25, 100, 50));
};

// Same image, Cover: fills height and crops the overflow left/right.
auto tCoverWide = test("CameraView/computeImageAreaCoverWide") = []
{
    auto rect =
        CameraView::computeImageArea(100, 100, 200, 100, CameraView::Fit::Cover);
    check(rectEquals(rect, -50, 0, 200, 100));
};

// A 1:2 image in a 1:1 view: Contain fills height and letterboxes left/right.
auto tContainTall = test("CameraView/computeImageAreaContainTall") = []
{
    auto rect =
        CameraView::computeImageArea(100, 100, 100, 200, CameraView::Fit::Contain);
    check(rectEquals(rect, 25, 0, 50, 100));
};

// Same image, Cover: fills width and crops top/bottom.
auto tCoverTall = test("CameraView/computeImageAreaCoverTall") = []
{
    auto rect =
        CameraView::computeImageArea(100, 100, 100, 200, CameraView::Fit::Cover);
    check(rectEquals(rect, 0, -50, 100, 200));
};

// A degenerate (no-pixels) frame fills the whole view regardless of fit.
auto tDegenerate = test("CameraView/computeImageAreaDegenerate") = []
{
    auto rect = CameraView::computeImageArea(100, 100, 0, 0, CameraView::Fit::Cover);
    check(rectEquals(rect, 0, 0, 100, 100));
};

// A 2:1 sensor frame turned a quarter is shown as 1:2, so Contain letterboxes
// left/right as for a tall image.
auto tContainQuarterTurn = test("CameraView/computeImageAreaContainQuarterTurn") = []
{
    auto rect = CameraView::computeImageArea(
        100, 100, 200, 100, CameraView::Fit::Contain, 90);
    check(rectEquals(rect, 25, 0, 50, 100));

    auto opposite = CameraView::computeImageArea(
        100, 100, 200, 100, CameraView::Fit::Contain, 270);
    check(rectEquals(opposite, 25, 0, 50, 100));
};

// A half turn keeps the frame's own aspect.
auto tContainHalfTurn = test("CameraView/computeImageAreaContainHalfTurn") = []
{
    auto rect = CameraView::computeImageArea(
        100, 100, 200, 100, CameraView::Fit::Contain, 180);
    check(rectEquals(rect, 0, 25, 100, 50));
};
