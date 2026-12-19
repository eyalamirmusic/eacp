#pragma once

struct ANativeActivity;

namespace eacp::Apps
{
// Null when there is none; set again for a recreated activity.
void setScreenAwakeActivity(ANativeActivity* activity);
} // namespace eacp::Apps
