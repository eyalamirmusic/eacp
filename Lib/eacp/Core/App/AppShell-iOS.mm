#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include "AppShell.h"
#include "../ObjC/Strings.h"
#include "../Utils/FilesPlatform.h"

namespace eacp::Apps
{
void setDockIconVisible(bool) {}

void setAppBadge(const std::string&) {}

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

void openURLInPlace(const std::string& url)
{
    openExternalURL(url);
}
} // namespace eacp::Apps
