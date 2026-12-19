#import <AppKit/AppKit.h>

#include "Alert.h"
#include "../ObjC/ObjC.h"
#include "../ObjC/Strings.h"
#include "../Threads/EventLoop-macOS.h"

namespace eacp::Apps
{
static NSAlertStyle alertStyleFor(AlertIcon icon)
{
    switch (icon)
    {
        case AlertIcon::warning:
            return NSAlertStyleWarning;
        case AlertIcon::error:
            return NSAlertStyleCritical;
        case AlertIcon::info:
            break;
    }

    return NSAlertStyleInformational;
}

static NSString* alertText(const std::string& text)
{
    auto* string = Strings::toNSString(text);
    return string != nil ? string : @"";
}

static bool escapeNeedsMonitor(const AlertOptions& options)
{
    return options.cancelButton == options.defaultButton;
}

static void assignKeys(NSAlert* alert, const AlertOptions& options)
{
    auto* buttons = alert.buttons;

    for (NSButton* button in buttons)
        button.keyEquivalent = @"";

    if (options.cancelButton && !escapeNeedsMonitor(options))
        buttons[(NSUInteger) *options.cancelButton].keyEquivalent = @"\033";

    buttons[(NSUInteger) options.defaultButton].keyEquivalent = @"\r";
}

static id watchEscape(NSAlert* alert, const AlertOptions& options)
{
    if (!options.cancelButton || !escapeNeedsMonitor(options))
        return nil;

    auto response = NSAlertFirstButtonReturn + *options.cancelButton;
    constexpr auto escapeKeyCode = 53;

    return [NSEvent
        addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown
                                     handler:^NSEvent*(NSEvent* event) {
                                       if (event.keyCode != escapeKeyCode
                                           || event.window != alert.window)
                                           return event;

                                       [NSApp stopModalWithCode:response];
                                       return nil;
                                     }];
}

void Detail::showNativeAlert(const AlertOptions& options, AlertCallback onDismissed)
{
    if (Threads::Detail::isRootQuitPending())
    {
        answerUnshownAlert(options, onDismissed);
        return;
    }

    auto alert = ObjC::Ptr<NSAlert>([[NSAlert alloc] init]);

    alert.get().messageText = alertText(options.title);
    alert.get().informativeText = alertText(options.message);
    alert.get().alertStyle = alertStyleFor(options.icon);

    for (auto& title: options.buttons)
        [alert.get() addButtonWithTitle:alertText(title)];

    assignKeys(alert.get(), options);

    id escapeMonitor = watchEscape(alert.get(), options);
    auto response = [alert.get() runModal];

    if (escapeMonitor != nil)
        [NSEvent removeMonitor:escapeMonitor];

    Threads::Detail::resumeQuitAfterModal();

    onDismissed(answerForButton(options, (long) (response - NSAlertFirstButtonReturn)));
}
} // namespace eacp::Apps
