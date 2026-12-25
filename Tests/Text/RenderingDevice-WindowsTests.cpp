#include "Common.h"

#include <eacp/Core/Utils/Logging.h>
#include <eacp/Graphics/DComp-Windows.h>

#include <dxgi.h>

using namespace nano;
using namespace eacp;

namespace RenderingDeviceTests
{
constexpr UINT microsoftVendorId = 0x1414;
constexpr UINT basicRenderDriverDeviceId = 0x8c;

auto tDirect2DTakesWarp = test("RenderingDevice/forcedWarpDrawsDirect2DOnWarp") = []
{
    // Checked before the device is asked for, which would open the hardware.
    if (!getEnvFlag("EACP_D3D12_WARP"))
    {
        LOG("RenderingDevice: skipped, EACP_D3D12_WARP is not set");
        return;
    }

    check(Graphics::getD2DDevice() != nullptr);

    auto* device = Graphics::getDXGIDevice();
    check(device != nullptr);

    if (device == nullptr)
        return;

    auto adapter = Graphics::ComPtr<IDXGIAdapter> {};
    auto description = DXGI_ADAPTER_DESC {};

    const auto described = SUCCEEDED(device->GetAdapter(adapter.GetAddressOf()))
                           && SUCCEEDED(adapter->GetDesc(&description));
    check(described);

    LOGF("RenderingDevice: Direct2D draws on adapter {:04x}:{:04x}",
         description.VendorId,
         description.DeviceId);

    check(description.VendorId == microsoftVendorId);
    check(description.DeviceId == basicRenderDriverDeviceId);
};
} // namespace RenderingDeviceTests
