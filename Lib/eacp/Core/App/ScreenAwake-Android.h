#pragma once

struct ANativeActivity;

namespace eacp::Apps
{
// The activity whose window FLAG_KEEP_SCREEN_ON goes on, null when there is
// none. Set again for a recreated activity, whose new window gets the flag
// when a KeepScreenAwake is alive.
void setScreenAwakeActivity(ANativeActivity* activity);
} // namespace eacp::Apps
