#import <UIKit/UIKit.h>

#include "ScreenAwake.h"

namespace eacp::Apps::Detail
{
bool platformCanKeepScreenAwake()
{
    return true;
}

void setPlatformScreenAwake(bool awake)
{
    [UIApplication sharedApplication].idleTimerDisabled = awake ? YES : NO;
}
} // namespace eacp::Apps::Detail
