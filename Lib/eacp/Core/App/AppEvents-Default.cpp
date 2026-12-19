#include "AppEvents.h"

namespace eacp::Apps
{
bool isSystemPoweringOff()
{
    return false;
}

void Detail::observeSystemPowerOff() {}
} // namespace eacp::Apps
