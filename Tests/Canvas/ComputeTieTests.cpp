#include "ComputeCommon.h"
#include "TiedScenes.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>

using namespace CanvasTesting;
using namespace CanvasTiedScenes;

namespace CanvasComputeTieTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;

void checkTiedScenes(const std::string& test, Backend backend)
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

    for (const auto& tied: tiedScenes)
    {
        auto scene = tiedScene(tied);

        if (scene.width > ComputeCanvas::maxWidth)
            continue;

        auto canvas = ComputeCanvas {scene.width, scene.height, backend};
        nano::check(replayOn(canvas, scene, {}), scene.name + " is drawn");

        auto hash = hashMask(canvas.getMask());
        nano::check(
            hash == tied.hash,
            Strings::format(
                "{}: hash {:016x}, expected {:016x}", scene.name, hash, tied.hash));
    }
}

auto tExecutorTies = nano::test("Canvas/Compute/executorTiedPieces") = []
{ checkTiedScenes("Canvas/Compute/executorTiedPieces", Backend::executor); };

auto tDeviceTies = nano::test("Canvas/Compute/deviceTiedPieces") = []
{ checkTiedScenes("Canvas/Compute/deviceTiedPieces", Backend::device); };
} // namespace CanvasComputeTieTests
