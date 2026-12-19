#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include "App.h"
#include "../ObjC/Strings.h"
#include "../Utils/FilesPlatform.h"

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
    return [NSBundle.mainBundle pathForResource:@"embedded"
                                         ofType:@"mobileprovision"]
           == nil;
}

void openExternalURL(const std::string& url)
{
    eacp::Detail::openUrlWithSystem(url);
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
