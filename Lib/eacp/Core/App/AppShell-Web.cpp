#include "AppShell.h"

extern "C"
{
    void eacp_web_open_url(const char* url);
    void eacp_web_navigate(const char* url);
}

namespace eacp::Apps
{
void setDockIconVisible(bool) {}

void setAppBadge(const std::string&) {}

bool isDistributionSigned()
{
    return false;
}

void openExternalURL(const std::string& url)
{
    eacp_web_open_url(url.c_str());
}

void openURLInPlace(const std::string& url)
{
    eacp_web_navigate(url.c_str());
}
} // namespace eacp::Apps
