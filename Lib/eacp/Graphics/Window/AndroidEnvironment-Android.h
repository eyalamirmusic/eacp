#pragma once

struct ANativeActivity;

namespace eacp::Graphics
{
// Sets variables from debug.<package>.env ("K=V K=V"), then from the launch
// intent's string extras, which win. Does nothing in a release build.
void importAndroidEnvironment(ANativeActivity* activity);
} // namespace eacp::Graphics
