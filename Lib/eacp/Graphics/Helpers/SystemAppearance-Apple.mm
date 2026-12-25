#include "SystemAppearance.h"
#include "SystemAppearanceChanges.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/ObjC/RuntimeClass.h>
#include <eacp/Core/Threads/ThreadUtils.h>

#import <Foundation/Foundation.h>
#import <TargetConditionals.h>

#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#endif

namespace eacp::Graphics
{

#if TARGET_OS_IPHONE

namespace
{
UITraitCollection* systemTraits()
{
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes)
        if ([scene isKindOfClass:[UIWindowScene class]])
            return ((UIWindowScene*) scene).traitCollection;

    return UIScreen.mainScreen.traitCollection;
}

// iOS flips the traits of a backgrounded app to take its switcher snapshots.
bool mayBePosingForSnapshots()
{
    return UIApplication.sharedApplication.applicationState
           == UIApplicationStateBackground;
}
} // namespace

bool isSystemDarkMode()
{
    return systemTraits().userInterfaceStyle == UIUserInterfaceStyleDark;
}

struct SystemAppearanceObserver::Native
{
    explicit Native(const ChangeCallback& onChange)
        : changes(isSystemDarkMode(), onChange)
        , announcements(
              systemAppearanceAnnouncements(),
              [this]
              {
                  if (!mayBePosingForSnapshots())
                      changes.update(isSystemDarkMode());
              },
              Listener::Modes::TriggerOnEvent)
        , enteringForeground(
              updateOn(UIApplicationWillEnterForegroundNotification),
              ObjC::RetainMode {})
        , becomingActive(updateOn(UIApplicationDidBecomeActiveNotification),
                         ObjC::RetainMode {})
    {
        Threads::assertMainThread();
    }

    ~Native()
    {
        Threads::assertMainThread();

        auto* center = NSNotificationCenter.defaultCenter;
        [center removeObserver:enteringForeground.get()];
        [center removeObserver:becomingActive.get()];
    }

    NSObject* updateOn(NSNotificationName name)
    {
        return [NSNotificationCenter.defaultCenter
            addObserverForName:name
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) {
                      changes.update(isSystemDarkMode());
                    }];
    }

    SystemAppearanceChanges changes;
    Listener announcements;
    ObjC::Ptr<NSObject> enteringForeground;
    ObjC::Ptr<NSObject> becomingActive;
};

#else

namespace
{
constexpr auto changesIvar = "changes";

void appearanceObserverObserveValue(
    id self, SEL, NSString*, id, NSDictionary*, void*)
{
    ObjC::getIvar<SystemAppearanceChanges*>(self, changesIvar)
        ->update(isSystemDarkMode());
}

Class appearanceObserverClass()
{
    static auto instance = []
    {
        auto builder =
            new ObjC::RuntimeClass<NSObject>("EacpSystemAppearanceObserver");

        builder->addIvar<void*>(changesIvar);
        builder->addMethod(
            @selector(observeValueForKeyPath:ofObject:change:context:),
            appearanceObserverObserveValue);

        return builder->registerClass();
    }();

    return instance;
}
} // namespace

struct SystemAppearanceObserver::Native
{
    explicit Native(const ChangeCallback& onChange)
        : changes(isSystemDarkMode(), onChange)
        , app(NSApp, ObjC::RetainMode {})
        , observer([[appearanceObserverClass() alloc] init])
    {
        Threads::assertMainThread();

        ObjC::getIvar<SystemAppearanceChanges*>(observer.get(), changesIvar) =
            &changes;
        [app.get() addObserver:observer.get()
                    forKeyPath:@"effectiveAppearance"
                       options:0
                       context:nullptr];
    }

    ~Native()
    {
        Threads::assertMainThread();
        [app.get() removeObserver:observer.get() forKeyPath:@"effectiveAppearance"];
    }

    SystemAppearanceChanges changes;
    ObjC::Ptr<NSApplication> app;
    ObjC::Ptr<NSObject> observer;
};

bool isSystemDarkMode()
{
    if (NSApp != nil)
    {
        auto* match = [NSApp.effectiveAppearance
            bestMatchFromAppearancesWithNames:@[
                NSAppearanceNameAqua, NSAppearanceNameDarkAqua
            ]];
        return [match isEqualToString:NSAppearanceNameDarkAqua];
    }

    auto* style =
        [NSUserDefaults.standardUserDefaults stringForKey:@"AppleInterfaceStyle"];
    return style != nil
           && [style caseInsensitiveCompare:@"Dark"] == NSOrderedSame;
}

#endif

SystemAppearanceObserver::SystemAppearanceObserver(const ChangeCallback& onChange)
    : impl(onChange)
{
}

} // namespace eacp::Graphics
