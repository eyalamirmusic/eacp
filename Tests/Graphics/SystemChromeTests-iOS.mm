#import <UIKit/UIKit.h>

#include "Common.h"

#include <eacp/Graphics/Window/SystemChrome-iOS.h>

// The UIKit half of the system chrome: the values as UIKit's masks and edges,
// the orientations an Info.plist declares, and a window's view controller
// answering UIKit's questions from what the window was last told. CI builds it
// with the rest of the simulator build; nothing in CI runs it.

namespace SystemChromeIOSTests
{
using namespace nano;
using namespace eacp::Graphics;

namespace
{
UIViewController* controllerOf(Window& window)
{
    return ((__bridge UIWindow*) window.getHandle()).rootViewController;
}
} // namespace

auto tOrientationMasks = test("SystemChromeIOS/orientationMasks") = []
{
    check(uiOrientationMaskFrom(InterfaceOrientations::all())
          == UIInterfaceOrientationMaskAll);
    check(uiOrientationMaskFrom(InterfaceOrientations::allButUpsideDown())
          == UIInterfaceOrientationMaskAllButUpsideDown);
    check(uiOrientationMaskFrom(InterfaceOrientations::portrait())
          == UIInterfaceOrientationMaskPortrait);
    check(uiOrientationMaskFrom(InterfaceOrientations::landscape())
          == UIInterfaceOrientationMaskLandscape);
    check(uiOrientationMaskFrom({InterfaceOrientation::LandscapeLeft})
          == UIInterfaceOrientationMaskLandscapeLeft);
    check(uiOrientationMaskFrom({}) == 0);
};

auto tOrientationsFromUIKit = test("SystemChromeIOS/orientationsFromUIKit") = []
{
    check(interfaceOrientationFrom(UIInterfaceOrientationLandscapeRight)
          == InterfaceOrientation::LandscapeRight);
    check(interfaceOrientationFrom(UIInterfaceOrientationPortraitUpsideDown)
          == InterfaceOrientation::PortraitUpsideDown);
    check(!interfaceOrientationFrom(UIInterfaceOrientationUnknown).has_value());
};

auto tDeclaredOrientations = test("SystemChromeIOS/declaredOrientations") = []
{
    check(orientationsDeclaredIn(@{}, false) == InterfaceOrientations::all());

    auto* portraitOnly = @{@"UISupportedInterfaceOrientations" :
                               @[ @"UIInterfaceOrientationPortrait" ]};
    check(orientationsDeclaredIn(portraitOnly, false)
          == InterfaceOrientations::portrait());

    auto* withPad = @{
        @"UISupportedInterfaceOrientations" : @[ @"UIInterfaceOrientationPortrait" ],
        @"UISupportedInterfaceOrientations~ipad" : @[
            @"UIInterfaceOrientationLandscapeLeft",
            @"UIInterfaceOrientationLandscapeRight"
        ]
    };
    check(orientationsDeclaredIn(withPad, false) == InterfaceOrientations::portrait());
    check(orientationsDeclaredIn(withPad, true) == InterfaceOrientations::landscape());

    auto* unknownNames =
        @{@"UISupportedInterfaceOrientations" : @[ @"Sideways", @42 ]};
    check(orientationsDeclaredIn(unknownNames, false)
          == InterfaceOrientations::all());
};

auto tEdges = test("SystemChromeIOS/edges") = []
{
    check(uiRectEdgeFrom({}) == UIRectEdgeNone);
    check(uiRectEdgeFrom(ScreenEdges::all()) == UIRectEdgeAll);
    check(uiRectEdgeFrom({.bottom = true}) == UIRectEdgeBottom);
};

auto tControllerAnswersFromTheWindow =
    test("SystemChromeIOS/controllerAnswersFromTheWindow") = []
{
    auto window = Window {{.statusBar = SystemStatusBar::LightText}};
    auto* controller = controllerOf(window);

    check(!controller.prefersStatusBarHidden);
    check(controller.preferredStatusBarStyle == UIStatusBarStyleLightContent);
    check(!controller.prefersHomeIndicatorAutoHidden);
    check(controller.preferredScreenEdgesDeferringSystemGestures == UIRectEdgeNone);

    window.setStatusBar(SystemStatusBar::Hidden);
    window.setHomeIndicatorAutoHidden(true);
    window.setSystemGestureDeferredEdges({.bottom = true});

    check(controller.prefersStatusBarHidden);
    check(controller.prefersHomeIndicatorAutoHidden);
    check(controller.preferredScreenEdgesDeferringSystemGestures == UIRectEdgeBottom);

    window.setSupportedOrientations(InterfaceOrientations::landscape());
    auto declared = orientationsDeclaredIn([NSBundle mainBundle].infoDictionary,
                                           UIDevice.currentDevice.userInterfaceIdiom
                                               == UIUserInterfaceIdiomPad);
    check(controller.supportedInterfaceOrientations
          == uiOrientationMaskFrom(InterfaceOrientations::landscape().within(declared)));
};
} // namespace SystemChromeIOSTests
