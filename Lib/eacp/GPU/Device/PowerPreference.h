#pragma once

namespace eacp::GPU
{
enum class PowerPreference
{
    SystemDefault,
    LowPower,
    HighPerformance
};

// Before the first Device is used; a later call is ignored with a warning.
// EACP_GPU_POWER=default|low|high overrides it. Only Vulkan honours it so far.
void setPowerPreference(PowerPreference preference);

// What the next GPU choice will use: EACP_GPU_POWER when set, else the setter's.
PowerPreference getPowerPreference();
} // namespace eacp::GPU
