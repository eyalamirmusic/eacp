#include "ScreenAwake.h"

// The page half is ScreenAwake-Web.js, both calls proxied to the browser's
// main thread, where navigator.wakeLock lives.

extern "C" int eacp_web_screen_awake_supported();
extern "C" void eacp_web_screen_awake_set(int awake);

namespace eacp::Apps::Detail
{
bool platformCanKeepScreenAwake()
{
    return eacp_web_screen_awake_supported() != 0;
}

void setPlatformScreenAwake(bool awake)
{
    eacp_web_screen_awake_set(awake ? 1 : 0);
}
} // namespace eacp::Apps::Detail
