#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include "AppEvents.h"
#include "../ObjC/ObjC.h"

namespace eacp::Apps
{
namespace
{
bool s_systemIsPoweringOff = false;
} // namespace

bool isSystemPoweringOff()
{
    return s_systemIsPoweringOff;
}

void Detail::observeSystemPowerOff()
{
    static auto observer = ObjC::Ptr<NSObject>(
        [NSWorkspace.sharedWorkspace.notificationCenter
            addObserverForName:NSWorkspaceWillPowerOffNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) { s_systemIsPoweringOff = true; }],
        ObjC::RetainMode {});
    (void) observer;
}
} // namespace eacp::Apps
