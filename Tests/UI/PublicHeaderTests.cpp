#include <eacp/UI/UI.h>

#include <NanoTest/NanoTest.h>

namespace
{
struct Canvas
{
    int strokes = 3;
};
} // namespace

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

// Compiles only while the UI umbrella declares no eacp::Canvas.
auto tOwnCanvas = test("PublicHeaders/anAppsOwnCanvasIsNotAmbiguous") = []
{ check(Canvas {}.strokes == 3); };
