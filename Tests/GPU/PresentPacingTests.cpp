#include "Common.h"

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace PresentPacingTests
{
auto tPresentPacingSetting =
    test("PresentPacing/everyPlatformKeepsTheSettingAndNamesItsEffect") = []
{
    if (!hasDevice())
        return;

    auto view = GPUView {};
    check(view.presentPacing() == PresentPacing::PlatformDefault);

    for (auto pacing: {PresentPacing::WaitForDisplay,
                       PresentPacing::DontWait,
                       PresentPacing::PlatformDefault})
    {
        view.setPresentPacing(pacing);

        check(view.presentPacing() == pacing);
        check(view.effectivePresentPacing() != PresentPacing::PlatformDefault);
    }

    view.setPresentPacing(PresentPacing::WaitForDisplay);
    check(view.effectivePresentPacing() == PresentPacing::WaitForDisplay);
};
} // namespace PresentPacingTests
