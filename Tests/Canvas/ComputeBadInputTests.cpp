#include "BadInputScenes.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>

using namespace CanvasTesting;
using namespace CanvasBadInputScenes;

namespace CanvasComputeBadInputTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;
using CanvasGPU::ComputeColorCanvas;

std::optional<Vector<std::uint8_t>> computeBytes(const Scene& scene, Backend backend)
{
    if (isColorFormat(scene.format))
    {
        auto canvas = ComputeColorCanvas {scene.width, scene.height, backend};

        if (!replayOn(canvas, scene, {}))
            return std::nullopt;

        return bytesOf(canvas.getBitmap());
    }

    auto canvas = ComputeCanvas {scene.width, scene.height, backend};

    if (!replayOn(canvas, scene, {}))
        return std::nullopt;

    return bytesOf(canvas.getMask());
}

bool isBlank(const Vector<std::uint8_t>& bytes)
{
    for (auto value: bytes)
        if (value != 0)
            return false;

    return true;
}

void checkBadInput(const std::string& test, Backend backend)
{
    if (backend == Backend::device)
    {
        if (!ComputeCanvas::hasDevice())
        {
            reportSkipped(test, "no GPU adapter");
            return;
        }

        CanvasComputeCommon::requireAdapter();
    }

    for (const auto& c: badInputCases)
    {
        auto bad = badSceneOf(c);
        auto expected = replayBytes(sameSceneOf(c), {});
        auto drawn = computeBytes(bad, backend);
        nano::check(expected.has_value() && drawn.has_value(),
                    bad.name + " is drawn");

        if (expected && drawn)
            nano::check(*drawn == expected->first,
                        bad.name + " draws what the CPU draws for its equivalent");
    }

    for (auto shadowAlpha: {5.0, (double) NAN})
        nano::check(
            bytesOf(shadowedGlyph(ComputeColorCanvas {32, 32, backend}, shadowAlpha))
                == bytesOf(shadowedGlyph(ColorCanvas {32, 32},
                                         Canvas::unitInterval(shadowAlpha))),
            Strings::format("a glyph's shadow alpha of {} draws as on the CPU",
                            shadowAlpha));

    for (const auto& glyph: badGlyphs)
    {
        auto style = Canvas::GlyphStyle {};
        style.size = glyph.size;
        style.outlineEm = glyph.outlineEm;

        auto alpha = ComputeCanvas {32, 32, backend};
        alpha.fillGlyph(squareGlyph(), style, glyph.pen);
        nano::check(isBlank(bytesOf(alpha.getMask())),
                    std::string {glyph.name} + " draws nothing");

        auto color = ComputeColorCanvas {32, 32, backend};
        color.fillGlyph(squareGlyph(), style, glyph.pen);
        nano::check(isBlank(bytesOf(color.getBitmap())),
                    std::string {glyph.name} + " draws nothing in colour");
    }
}

void checkWideThinLines(const std::string& test, Backend backend)
{
    if (backend == Backend::device)
    {
        if (!ComputeCanvas::hasDevice())
        {
            reportSkipped(test, "no GPU adapter");
            return;
        }

        CanvasComputeCommon::requireAdapter();
    }

    for (auto tall: {false, true})
    {
        auto line = wideThinLine(tall);
        auto name = std::string {tall ? "a line down " : "a line across "}
                    + std::to_string(wideThinLength) + " pixels";
        auto expected = AlphaCanvas {line.width, line.height};
        expected.stroke(line.path, Canvas::StrokeStyle {}, {});

        auto canvas = ComputeCanvas {line.width, line.height, backend};
        canvas.stroke(line.path, Canvas::StrokeStyle {}, {});
        auto mask = canvas.getMask();
        nano::check(reachesItsEnd(mask, tall), name + " is drawn to its end");
        nano::check(mask.pixels == expected.getMask().pixels,
                    name + " draws what the CPU draws");
    }
}

auto tExecutorWideThin = nano::test("Canvas/Compute/executorWideThinLines") = []
{ checkWideThinLines("Canvas/Compute/executorWideThinLines", Backend::executor); };

auto tDeviceWideThin = nano::test("Canvas/Compute/deviceWideThinLines") = []
{ checkWideThinLines("Canvas/Compute/deviceWideThinLines", Backend::device); };

auto tExecutorBadInput = nano::test("Canvas/Compute/executorBadInput") = []
{ checkBadInput("Canvas/Compute/executorBadInput", Backend::executor); };

auto tDeviceBadInput = nano::test("Canvas/Compute/deviceBadInput") = []
{ checkBadInput("Canvas/Compute/deviceBadInput", Backend::device); };
} // namespace CanvasComputeBadInputTests
