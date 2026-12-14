#include "Window.h"
#include "SystemChrome-iOS.h"
#include "../Graphics/Keyboard.h"
#include "../Primitives/GraphicUtils.h"
#import <UIKit/UIKit.h>

// What UIKit asks the root view controller about the system chrome, answered
// from the window's options; Window::Native::applySystemChrome keeps them in
// step and tells UIKit to ask again.
@interface WindowViewController : UIViewController
{
@public
    eacp::Graphics::SystemStatusBar statusBar;
    BOOL homeIndicatorAutoHidden;
    UIRectEdge deferredSystemGestureEdges;
    UIInterfaceOrientationMask orientationMask;
}
@end

@implementation WindowViewController

- (instancetype)init
{
    self = [super init];

    if (self)
    {
        statusBar = eacp::Graphics::SystemStatusBar::Hidden;
        homeIndicatorAutoHidden = NO;
        deferredSystemGestureEdges = UIRectEdgeNone;
        orientationMask = UIInterfaceOrientationMaskAll;
    }

    return self;
}

- (BOOL)prefersHomeIndicatorAutoHidden
{
    return homeIndicatorAutoHidden;
}

- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures
{
    return deferredSystemGestureEdges;
}

- (BOOL)prefersStatusBarHidden
{
    return statusBar == eacp::Graphics::SystemStatusBar::Hidden;
}

- (UIStatusBarStyle)preferredStatusBarStyle
{
    using eacp::Graphics::SystemStatusBar;

    switch (statusBar)
    {
        case SystemStatusBar::LightText:
            return UIStatusBarStyleLightContent;
        case SystemStatusBar::DarkText:
            return UIStatusBarStyleDarkContent;
        case SystemStatusBar::Hidden:
        case SystemStatusBar::Automatic:
            return UIStatusBarStyleDefault;
    }

    return UIStatusBarStyleDefault;
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations
{
    return orientationMask;
}

@end

namespace eacp::Graphics
{
namespace
{
// The part of the window under the keyboard's frame; the notification gives
// that frame in screen coordinates.
float heightCoveredByKeyboard(UIWindow* window, CGRect keyboardFrameOnScreen)
{
    auto keyboardFrame = [window convertRect:keyboardFrameOnScreen
                         fromCoordinateSpace:window.screen.coordinateSpace];
    auto covered = CGRectIntersection(window.bounds, keyboardFrame);

    if (CGRectIsNull(covered))
        return 0.f;

    return (float) covered.size.height;
}

SoftwareKeyboardChange softwareKeyboardChangeFrom(UIWindow* window,
                                                  NSNotification* notification)
{
    auto* info = notification.userInfo;
    auto endFrame = [info[UIKeyboardFrameEndUserInfoKey] CGRectValue];

    auto change = SoftwareKeyboardChange {};
    change.coveredHeight = heightCoveredByKeyboard(window, endFrame);
    change.animationSeconds =
        [info[UIKeyboardAnimationDurationUserInfoKey] doubleValue];
    return change;
}

bool isPad()
{
    return [UIDevice currentDevice].userInterfaceIdiom == UIUserInterfaceIdiomPad;
}

NSDictionary* infoPlist()
{
    return [NSBundle mainBundle].infoDictionary;
}

InterfaceOrientations orientationsTheAppDeclares()
{
    return orientationsDeclaredIn(infoPlist(), isPad());
}

// An iPad app that can share the screen is turned however the device is held,
// whatever its view controller says.
bool canLockOrientation()
{
    return !isPad() || [infoPlist()[@"UIRequiresFullScreen"] boolValue];
}

// iOS 16 rotates to an allowed orientation when asked; iOS 15 can only be
// asked to try the device's, which it does when that one is allowed.
void requestOrientationUpdate(UIWindow* window,
                              WindowViewController* viewController,
                              UIInterfaceOrientationMask mask)
{
    if (@available(iOS 16.0, *))
    {
        [viewController setNeedsUpdateOfSupportedInterfaceOrientations];

        auto* scene = window.windowScene;

        if (scene == nil)
            return;

        auto preferences = ObjC::Ptr<UIWindowSceneGeometryPreferencesIOS>(
            [[UIWindowSceneGeometryPreferencesIOS alloc]
                initWithInterfaceOrientations:mask]);
        [scene requestGeometryUpdateWithPreferences:preferences.get()
                                       errorHandler:^(NSError*) {
                                       }];
    }
    else
    {
        [UIViewController attemptRotationToDeviceOrientation];
    }
}
} // namespace

struct Window::Native
{
    Native(const WindowOptions& options, WindowEvents& events)
    {
        UIWindowScene* windowScene = nil;
        for (UIScene* scene in [UIApplication sharedApplication].connectedScenes)
        {
            if ([scene isKindOfClass:[UIWindowScene class]])
            {
                windowScene = (UIWindowScene*) scene;
                break;
            }
        }

        if (windowScene)
        {
            window = [[UIWindow alloc] initWithWindowScene:windowScene];
        }
        else
        {
            window = [[UIWindow alloc] initWithFrame:[[UIScreen mainScreen] bounds]];
        }

        viewController = [[WindowViewController alloc] init];
        copySystemChrome(options);
        window.get().rootViewController = viewController.get();
        window.get().backgroundColor = [UIColor blackColor];

        [window.get() makeKeyAndVisible];

        observeSoftwareKeyboard(events);
    }

    void copySystemChrome(const WindowOptions& options)
    {
        auto* controller = viewController.get();
        auto orientations =
            options.supportedOrientations.within(orientationsTheAppDeclares());

        controller->statusBar = options.statusBar;
        controller->homeIndicatorAutoHidden = options.homeIndicatorAutoHidden;
        controller->deferredSystemGestureEdges =
            uiRectEdgeFrom(options.deferredSystemGestureEdges);
        controller->orientationMask = uiOrientationMaskFrom(orientations);
    }

    void applySystemChrome(const WindowOptions& options, bool orientationsChanged)
    {
        copySystemChrome(options);

        auto* controller = viewController.get();
        [controller setNeedsStatusBarAppearanceUpdate];
        [controller setNeedsUpdateOfHomeIndicatorAutoHidden];
        [controller setNeedsUpdateOfScreenEdgesDeferringSystemGestures];

        if (orientationsChanged)
            requestOrientationUpdate(window.get(), controller, controller->orientationMask);
    }

    std::optional<InterfaceOrientation> getInterfaceOrientation() const
    {
        auto* scene = getWindow().windowScene;

        if (scene == nil)
            return {};

        return interfaceOrientationFrom(scene.interfaceOrientation);
    }

    // UIKeyboardWillChangeFrame covers coming up, changing height and going
    // down alike: a keyboard going down ends below the window.
    void observeSoftwareKeyboard(WindowEvents& events)
    {
        auto* uiWindow = window.get();
        auto* windowEvents = &events;
        auto* center = [NSNotificationCenter defaultCenter];
        auto* observer =
            [center addObserverForName:UIKeyboardWillChangeFrameNotification
                                object:nil
                                 queue:nil
                            usingBlock:^(NSNotification* notification) {
                              windowEvents->onSoftwareKeyboardChanged(
                                  softwareKeyboardChangeFrom(uiWindow, notification));
                            }];

        keyboardObserver = ObjC::Ptr<NSObject>(observer, ObjC::RetainMode {});
    }

    void setTitle(const std::string&)
    {
    }

    void setContentView(void* contentView)
    {
        auto v = (__bridge UIView*) contentView;
        viewController.get().view = v;
        v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    }

    UIWindow* getWindow() { return window.get(); }
    UIWindow* getWindow() const { return const_cast<UIWindow*>(window.get()); }

    ~Native()
    {
        [[NSNotificationCenter defaultCenter] removeObserver:keyboardObserver.get()];
        window.get().hidden = YES;
        window.get().rootViewController = nil;
    }

    ObjC::Ptr<UIWindow> window;
    ObjC::Ptr<WindowViewController> viewController;
    ObjC::Ptr<NSObject> keyboardObserver;
};

Window::Window(const WindowOptions& optionsToUse)
    : options(optionsToUse)
    , impl(options, events)
{
    events.input.activationChanged(true);
}

void Window::setTitle(const std::string& title)
{
    impl->setTitle(title);
}

void Window::setContentView(View& view)
{
    contentLink.attach(&view, this);
    impl->setContentView(view.getHandle());
}

void Window::toFront()
{
    // iOS apps are single-window; there's nothing to bring to the front.
}

void Window::setVisible(bool)
{
    // iOS apps are single-window; there's nothing to hide or show.
}

bool Window::isVisible()
{
    // iOS apps are single-window; the window is always on screen.
    return true;
}

Point Window::getPosition() const
{
    // iOS apps are single-window and fill the screen; there is no position to
    // report.
    return {};
}

void Window::setPosition(Point)
{
    // iOS apps are single-window; there's nowhere to move to.
}

Point Window::getSize() const
{
    auto bounds = impl->getWindow().bounds.size;
    return {(float) bounds.width, (float) bounds.height};
}

void Window::setSize(Point)
{
    // iOS apps are single-window and fill the screen; the size is not ours.
}

void Window::minimize()
{
    // iOS apps are single-window; there's nothing to minimize.
}

void Window::toggleMaximize()
{
    // iOS windows always fill the screen; there's nothing to toggle.
}

void Window::setFullScreen(bool)
{
    // iOS windows always fill the screen; there's nothing to switch.
}

bool Window::isFullScreen() const
{
    return true;
}

SystemChromeSupport getSystemChromeSupport()
{
    return {.statusBar = true,
            .homeIndicator = true,
            .systemGestureEdges = true,
            .orientationLock = canLockOrientation()};
}

void Window::systemChromeChanged(bool orientationsChanged)
{
    impl->applySystemChrome(options, orientationsChanged);
}

std::optional<InterfaceOrientation> Window::getInterfaceOrientation() const
{
    return impl->getInterfaceOrientation();
}

void* Window::getHandle()
{
    return impl->getWindow();
}

Window::~Window() = default;

// No pointer on iOS; mouse lock is meaningless there.
void Window::setMouseLocked(bool) {}

bool Window::isMouseLocked() const
{
    return false;
}

bool Window::isKeyPressed(uint16_t virtualKeyCode) const
{
    return Keyboard::isKeyPressed(virtualKeyCode);
}

ModifierKeys Window::getModifiers() const
{
    return Keyboard::getModifiers();
}

} // namespace eacp::Graphics
