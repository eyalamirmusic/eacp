#include "AppShell.h"

#include "../Utils/FilesPlatform.h"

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
    eacp::Detail::openUrlWithSystem(url);
}

void openURLInPlace(const std::string& url)
{
    openExternalURL(url);
}
} // namespace eacp::Apps
