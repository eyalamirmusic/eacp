#include "Common.h"

#include <eacp/Core/Utils/Logging.h>

#include <NanoTest/NanoTest.h>

namespace DevicePresenceTests
{
using namespace nano;

// The device cases return early without a device, and EACP_REQUIRE_GPU cannot
// reach a page's environment.
auto tPageHasADevice = test("UIDevice/thePageHasADevice") = []
{
    eacp::LOG("GPU device: ", eacp::GPU::Device::shared().name());
    check(hasDevice(), "the page has no WebGPU device");
};
} // namespace DevicePresenceTests
