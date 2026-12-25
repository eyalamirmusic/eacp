#include "Common.h"

#include <eacp/Text/CanvasGlyphs.h>

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace CanvasMaskTests
{
auto tMaskLimits = test("CanvasMask/oneThatWouldPassTheLargestSideIsLeftEmpty") = []
{
    constexpr auto emsWide = 100.0;

    auto wide = Canvas::Path {};
    wide.addRect({0.0, 0.0, emsWide * canvasOutlineEm, canvasOutlineEm / 100.0});

    const auto bitmapAt = [](const Canvas::Path& outline, double size)
    {
        auto bitmap = GlyphBitmap {};
        check(drawCanvasMask(bitmap, outline, canvasStyleOf(size, {}), {}));
        return bitmap;
    };

    const auto held = bitmapAt(wide, 160.0);

    check(held.width >= 16000 && held.height > 0);
    check((int) held.pixels.size() == held.width * held.height);
    check(bitmapAt(wide, 165.0).isEmpty(), "too wide, at a size that is not");

    auto dot = Canvas::Path {};
    dot.addEllipse({0.0, 0.0, 2.0, 2.0});

    check(!bitmapAt(dot, largestCanvasMaskSide).isEmpty());

    for (const auto size: {1e6, 1e9, 1e18, 1e300})
        check(bitmapAt(dot, size).isEmpty(), Strings::format("{} pixels", size));
};
} // namespace CanvasMaskTests
