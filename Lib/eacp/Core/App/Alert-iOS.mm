#import <UIKit/UIKit.h>

#include "Alert.h"
#include "Presenting-iOS.h"
#include "../ObjC/Strings.h"
#include "../Threads/EventLoop.h"

namespace eacp::Apps
{
// How long an alert waits for somewhere to be presented from: a scene still
// connecting at launch, a view controller mid-transition.
constexpr auto presentRetries = 50;
constexpr auto presentRetryDelay = Time::MS {100};

static NSString* alertText(const std::string& text)
{
    auto* string = Strings::toNSString(text);
    return string != nil ? string : @"";
}

static UIAlertActionStyle actionStyleFor(const AlertOptions& options, int index)
{
    if (options.cancelButton == index)
        return UIAlertActionStyleCancel;

    return UIAlertActionStyleDefault;
}

static UIAlertController* makeAlert(const AlertOptions& options,
                                    const AlertCallback& onDismissed)
{
    auto* alert = [UIAlertController
        alertControllerWithTitle:alertText(options.title)
                         message:alertText(options.message)
                  preferredStyle:UIAlertControllerStyleAlert];

    for (auto index = 0; index < options.buttons.size(); ++index)
    {
        auto* action = [UIAlertAction actionWithTitle:alertText(options.buttons[index])
                                                style:actionStyleFor(options, index)
                                              handler:^(UIAlertAction*) {
                                                onDismissed(index);
                                              }];
        [alert addAction:action];

        if (index == options.defaultButton)
            alert.preferredAction = action;
    }

    return alert;
}

// Tries again on a later turn while nothing can present it, and answers it as
// unanswered once the retries run out, so a refused presentation never leaves
// the caller waiting.
static void presentAlert(const AlertOptions& options,
                         const AlertCallback& onDismissed,
                         int retriesLeft)
{
    auto retry = [&]
    {
        if (retriesLeft == 0)
        {
            Detail::answerUnshownAlert(options, onDismissed);
            return;
        }

        Threads::callAfter(presentRetryDelay,
                           [options, onDismissed, retriesLeft]
                           { presentAlert(options, onDismissed, retriesLeft - 1); });
    };

    auto* presenter = Detail::presentingController();

    if (! Detail::canPresentFrom(presenter))
    {
        retry();
        return;
    }

    auto* alert = makeAlert(options, onDismissed);
    [presenter presentViewController:alert animated:YES completion:nil];

    if (alert.presentingViewController == nil)
        retry();
}

// iOS alerts carry no icon; AlertOptions::icon has nothing to set here.
void Detail::showNativeAlert(const AlertOptions& options, AlertCallback onDismissed)
{
    presentAlert(options, onDismissed, presentRetries);
}
} // namespace eacp::Apps
