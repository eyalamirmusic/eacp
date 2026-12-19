#include "App.h"

extern "C"
{
    void eacp_web_open_url(const char* url);
}

namespace eacp::Apps
{
void setDockIconVisible(bool) {}

void setAppBadge(const std::string&) {}

bool isSystemPoweringOff()
{
    return false;
}

void Detail::observeSystemPowerOff() {}

bool isDistributionSigned()
{
    return false;
}

void openExternalURL(const std::string& url)
{
    eacp_web_open_url(url.c_str());
}

Vector<std::string> chooseFiles(const FilePickerOptions&)
{
    return {};
}

std::optional<std::string> chooseSaveFile(const FileSaveOptions&)
{
    return std::nullopt;
}

std::optional<std::string> chooseDirectory()
{
    return std::nullopt;
}
} // namespace eacp::Apps
