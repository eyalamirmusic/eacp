#include "TiedScenes.h"

using namespace CanvasTesting;
using namespace CanvasTiedScenes;

namespace CanvasTieTests
{
auto tTiedPieces = nano::test("Canvas/Coverage/tiedPiecesDrawTheSameEverywhere") = []
{
    for (const auto& tied: tiedScenes)
    {
        auto scene = tiedScene(tied);
        auto mask = replay(scene);
        nano::check(mask.has_value(), scene.name + " is drawn");

        if (!mask)
            continue;

        auto hash = hashMask(*mask);
        nano::check(
            hash == tied.hash,
            Strings::format(
                "{}: hash {:016x}, expected {:016x}", scene.name, hash, tied.hash));
    }
};
} // namespace CanvasTieTests
