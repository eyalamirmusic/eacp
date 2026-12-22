#include "Common.h"

#include <eacp/Graphics/DComp-Windows.h>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

using Graphics::Detail::DeviceFault;

namespace
{
struct BlueClearView final : GPUView
{
    void render(Frame& frame) override
    {
        auto pass = frame.beginPass({{0.f, 0.f, 1.f, 1.f}});
    }
};
} // namespace

auto tPlainSnapshotSkipsCompositor =
    test("GPUSnapshot/plainSnapshotOpensNoCompositor") = []
{
    if (!hasDevice())
        return;

    auto view = BlueClearView {};
    view.setBounds({0.f, 0.f, 41.f, 27.f});

    Graphics::Detail::injectDeviceFault(DeviceFault::SnapshotCreateDeviceContext,
                                        E_FAIL);
    auto image = view.renderToImage(1.f);
    auto unusedFault = Graphics::Detail::takeInjectedDeviceFault(
        DeviceFault::SnapshotCreateDeviceContext);

    check(image.isValid());
    check(unusedFault == E_FAIL);
};
