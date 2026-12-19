#include "Window.h"
#include "Window-macOS.h"
#include "MouseLock-macOS.h"
#include "../View/View-MacOS.h"
#include "../Graphics/Keyboard.h"
#include "../Helpers/ImageConversion-macOS.h"
#include "../Primitives/GraphicUtils.h"
#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/ObjC/RuntimeClass.h>
#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/EventLoop-macOS.h>
#import <Cocoa/Cocoa.h>
#include <algorithm>
#include <memory>

namespace
{
// `inset` in points from the window's top-left; does nothing in full screen.
void repositionTrafficLights(NSWindow* window, NSPoint inset)
{
    if (window.styleMask & NSWindowStyleMaskFullScreen)
        return;

    NSButton* close = [window standardWindowButton:NSWindowCloseButton];
    NSButton* miniaturize =
        [window standardWindowButton:NSWindowMiniaturizeButton];
    NSButton* zoom = [window standardWindowButton:NSWindowZoomButton];

    if (close == nil || miniaturize == nil || zoom == nil)
        return;

    NSView* container = close.superview;
    CGFloat containerHeight = NSHeight(container.frame);
    CGFloat spacing = NSMinX(miniaturize.frame) - NSMinX(close.frame);

    NSButton* buttons[] = {close, miniaturize, zoom};
    for (int i = 0; i < 3; ++i)
    {
        NSRect frame = buttons[i].frame;
        frame.origin.x = inset.x + i * spacing;
        frame.origin.y = containerHeight - inset.y - NSHeight(frame);
        buttons[i].frame = frame;
    }
}

void requestActivation()
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
}

bool workspaceReportsThisAppFrontmost()
{
    return NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier
           == NSProcessInfo.processInfo.processIdentifier;
}

// Bundled apps only.
void reopenSelfViaLaunchServices()
{
    auto* bundle = [NSBundle mainBundle];
    if (! [bundle.bundlePath.pathExtension isEqualToString:@"app"])
        return;

    if (workspaceReportsThisAppFrontmost())
        return;

    auto* configuration = [NSWorkspaceOpenConfiguration configuration];
    configuration.activates = YES;
    [[NSWorkspace sharedWorkspace] openApplicationAtURL:bundle.bundleURL
                                          configuration:configuration
                                      completionHandler:nil];
}

constexpr auto activationPollSeconds = 0.25;
constexpr auto activationAttempts = 8;

void ensureAppBecomesActive()
{
    static auto polling = false;
    if (polling || NSApp.active)
        return;

    requestActivation();
    polling = true;

    __block auto attempt = 0;
    [NSTimer scheduledTimerWithTimeInterval:activationPollSeconds
                                    repeats:YES
                                      block:^(NSTimer* timer)
                                      {
                                          ++attempt;

                                          if (NSApp.active
                                              || attempt > activationAttempts)
                                          {
                                              polling = false;
                                              [timer invalidate];
                                              return;
                                          }

                                          if (attempt % 2 == 1)
                                              reopenSelfViaLaunchServices();
                                          else
                                              requestActivation();
                                      }];
}

constexpr auto launchActivationGraceSeconds = 0.3;

void raiseFrontWindowAboveOtherApps()
{
    for (NSWindow* window in NSApp.orderedWindows)
    {
        if (window.visible)
        {
            [window orderFrontRegardless];
            return;
        }
    }
}

void activateIfStillInactive()
{
    if (NSApp.active)
        return;

    raiseFrontWindowAboveOtherApps();
    ensureAppBecomesActive();
}

void activateOnceLaunchHasSettled()
{
    static auto scheduled = false;
    if (scheduled)
        return;

    scheduled = true;

    eacp::Threads::Detail::callWhenAppFinishedLaunching(
        []
        {
            [NSTimer scheduledTimerWithTimeInterval:launchActivationGraceSeconds
                                            repeats:NO
                                              block:^(NSTimer*)
                                              { activateIfStillInactive(); }];
        });
}
} // namespace

namespace eacp::Graphics
{
bool detail::cursorWasWarped = false;

namespace
{
BOOL canBecomeKeyWindow(id, SEL)
{
    return YES;
}

Class getKeyableBorderlessWindowClass()
{
    static auto instance = []
    {
        auto builder =
            new ObjC::RuntimeClass<NSWindow>("EacpKeyableBorderlessWindow");
        builder->addMethod(@selector(canBecomeKeyWindow), canBecomeKeyWindow);
        builder->registerClass();
        return builder;
    }();

    return instance->get();
}

double primaryScreenTop()
{
    NSScreen* primary = NSScreen.screens.firstObject;
    return primary != nil ? NSMaxY(primary.frame) : 0.0;
}

Point toScreenPoint(NSRect frame)
{
    return {(float) frame.origin.x, (float) (primaryScreenTop() - NSMaxY(frame))};
}

// Created with the delegate, deleted in its dealloc.
struct WindowDelegateState
{
    Callback cb = [] {};
    ResizeCallback onResize;
    SizeConstraint sizeConstraint;
    std::optional<Point> liveResizeStart;
    bool hidesOnClose = false;
    WindowEvents* events = nullptr;
    std::function<void(bool)> onKeyStateChanged;
    bool keepTrafficLightsPositioned = false;
    NSPoint trafficLightInset {};
};

WindowDelegateState* getDelegateState(id self)
{
    return (WindowDelegateState*) ObjC::getIvar<void*>(self, "state");
}

void windowWillClose(id self, SEL, NSNotification*)
{
    getDelegateState(self)->cb();
}

BOOL windowShouldClose(id self, SEL, NSWindow* sender)
{
    auto* state = getDelegateState(self);

    if (!state->hidesOnClose)
        return YES;

    [sender orderOut:nil];

    if (state->events != nullptr)
        state->events->onHidden();

    return NO;
}

Point currentContentSize(NSWindow* window)
{
    auto content = [window contentRectForFrameRect:[window frame]].size;
    return {(float) content.width, (float) content.height};
}

Point contentSizeForFrameSize(NSWindow* window, NSSize frameSize)
{
    auto frame = NSMakeRect(0, 0, frameSize.width, frameSize.height);
    auto content = [window contentRectForFrameRect:frame].size;
    return {(float) content.width, (float) content.height};
}

NSSize frameSizeForContentSize(NSWindow* window, Point content)
{
    auto contentRect = NSMakeRect(0, 0, content.x, content.y);
    return [window frameRectForContentRect:contentRect].size;
}

NSSize windowWillResize(id self, SEL, NSWindow* sender, NSSize frameSize)
{
    auto* state = getDelegateState(self);
    auto proposed = contentSizeForFrameSize(sender, frameSize);

    if (!state->liveResizeStart)
        state->liveResizeStart = currentContentSize(sender);

    auto axis = resizeAxisBetween(*state->liveResizeStart, proposed);
    auto allowed = state->sizeConstraint({proposed, axis});
    return frameSizeForContentSize(sender, allowed);
}

void windowWillStartLiveResize(id self, SEL, NSNotification* notification)
{
    auto* window = (NSWindow*) notification.object;
    getDelegateState(self)->liveResizeStart = currentContentSize(window);
}

void windowDidEndLiveResize(id self, SEL, NSNotification*)
{
    getDelegateState(self)->liveResizeStart.reset();
}

NSRect windowWillUseStandardFrame(id self, SEL, NSWindow* sender, NSRect defaultFrame)
{
    auto* state = getDelegateState(self);
    auto available = contentSizeForFrameSize(sender, defaultFrame.size);
    auto allowed = fitWithin(state->sizeConstraint, available);
    auto size = frameSizeForContentSize(sender, allowed);

    return NSMakeRect(defaultFrame.origin.x,
                      NSMaxY(defaultFrame) - size.height,
                      size.width,
                      size.height);
}

NSSize windowWillUseFullScreenContentSize(id self,
                                          SEL,
                                          NSWindow*,
                                          NSSize proposedSize)
{
    auto* state = getDelegateState(self);
    auto available = Point {(float) proposedSize.width, (float) proposedSize.height};
    auto allowed = fitWithin(state->sizeConstraint, available);
    return NSMakeSize(allowed.x, allowed.y);
}

void windowDidResize(id self, SEL, NSNotification* notification)
{
    auto* state = getDelegateState(self);
    auto* window = (NSWindow*) notification.object;

    if (state->keepTrafficLightsPositioned)
        repositionTrafficLights(window, state->trafficLightInset);

    if (!state->onResize)
        return;

    auto content = [window contentRectForFrameRect:[window frame]];
    state->onResize((int) content.size.width, (int) content.size.height);
}

void windowDidMove(id self, SEL, NSNotification* notification)
{
    auto* state = getDelegateState(self);

    if (state->events == nullptr)
        return;

    state->events->onMoved(toScreenPoint([(NSWindow*) notification.object frame]));
}

void notifyKeyState(id self, bool isKey)
{
    auto* state = getDelegateState(self);

    if (state->onKeyStateChanged)
        state->onKeyStateChanged(isKey);

    if (state->events != nullptr)
        state->events->input.activationChanged(isKey);

    if (state->events != nullptr && state->events->onActivationChanged)
        state->events->onActivationChanged(isKey);
}

void windowDidBecomeKey(id self, SEL, NSNotification*)
{
    notifyKeyState(self, true);
}

void windowDidResignKey(id self, SEL, NSNotification*)
{
    notifyKeyState(self, false);
}

void deallocDelegate(id self, SEL)
{
    delete getDelegateState(self);
    ObjC::sendSuper<void>(self, [NSObject class], @selector(dealloc));
}

Class getWindowDelegateClass()
{
    static auto instance = []
    {
        auto builder =
            new ObjC::RuntimeClass<NSObject>("EacpWindowDelegateBridge");

        builder->addIvar<void*>("state");
        builder->addProtocol(@protocol(NSWindowDelegate));

        builder->addMethod(@selector(windowWillClose:), windowWillClose);
        builder->addMethod(@selector(windowShouldClose:), windowShouldClose);
        builder->addMethod(@selector(windowWillResize:toSize:),
                           windowWillResize);
        builder->addMethod(@selector(windowWillStartLiveResize:),
                           windowWillStartLiveResize);
        builder->addMethod(@selector(windowDidEndLiveResize:),
                           windowDidEndLiveResize);
        builder->addMethod(@selector(windowWillUseStandardFrame:defaultFrame:),
                           windowWillUseStandardFrame);
        builder->addMethod(@selector(window:willUseFullScreenContentSize:),
                           windowWillUseFullScreenContentSize);
        builder->addMethod(@selector(windowDidResize:), windowDidResize);
        builder->addMethod(@selector(windowDidMove:), windowDidMove);
        builder->addMethod(@selector(windowDidBecomeKey:), windowDidBecomeKey);
        builder->addMethod(@selector(windowDidResignKey:), windowDidResignKey);
        builder->addMethod(@selector(dealloc), deallocDelegate);

        builder->registerClass();
        return builder;
    }();

    return instance->get();
}
} // namespace

NSObject* createWindowDelegate(const WindowOptions& options)
{
    NSObject* bridge = [[getWindowDelegateClass() alloc] init];

    auto* state = new WindowDelegateState();
    state->cb = options.effectiveOnQuit();
    state->hidesOnClose = options.hidesOnClose;
    state->onResize = options.onResize;
    state->sizeConstraint = options.effectiveSizeConstraint();
    state->keepTrafficLightsPositioned =
        options.trafficLightPosition.has_value();

    if (options.trafficLightPosition)
        state->trafficLightInset = NSMakePoint(options.trafficLightPosition->x,
                                               options.trafficLightPosition->y);

    ObjC::getIvar<void*>(bridge, "state") = state;
    return bridge;
}

NSWindowStyleMask getFlag(WindowFlags flag)
{
    switch (flag)
    {
        case WindowFlags::Borderless:
            return NSWindowStyleMaskBorderless;
        case WindowFlags::Titled:
            return NSWindowStyleMaskTitled;
        case WindowFlags::Closable:
            return NSWindowStyleMaskClosable;
        case WindowFlags::Miniaturizable:
            return NSWindowStyleMaskMiniaturizable;
        case WindowFlags::Resizable:
            return NSWindowStyleMaskResizable;
        case WindowFlags::UnifiedTitleAndToolbar:
            return NSWindowStyleMaskUnifiedTitleAndToolbar;
        case WindowFlags::FullScreen:
            return NSWindowStyleMaskFullScreen;
        case WindowFlags::FullSizeContentView:
            return NSWindowStyleMaskFullSizeContentView;
        case WindowFlags::UtilityWindow:
            return NSWindowStyleMaskUtilityWindow;
        case WindowFlags::DocModalWindow:
            return NSWindowStyleMaskDocModalWindow;
        case WindowFlags::NonactivatingPanel:
            return NSWindowStyleMaskNonactivatingPanel;
        case WindowFlags::HUDWindow:
            return NSWindowStyleMaskHUDWindow;
    }

    return {};
}

NSWindowStyleMask getStyle(const WindowOptions& options)
{
    auto res = NSWindowStyleMask();

    for (auto& flag: options.flags)
        res |= getFlag(flag);

    return res;
}

struct Window::Native
{
    Native(const WindowOptions& options, WindowEvents& eventsToUse)
        : opts(options)
    {
        auto style = getStyle(options);
        auto initialSize = options.effectiveInitialSize();
        auto contentRect = NSMakeRect(0, 0, initialSize.x, initialSize.y);

        auto isBorderless = (style & NSWindowStyleMaskTitled) == 0;
        auto windowClass =
            isBorderless ? getKeyableBorderlessWindowClass() : [NSWindow class];

        handle = [[windowClass alloc] initWithContentRect:contentRect
                                                styleMask:style
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];

        delegate = createWindowDelegate(options);
        getDelegateState(delegate.get())->events = &eventsToUse;
        getDelegateState(delegate.get())->onKeyStateChanged = [this](bool isKey)
        {
            keyStateChanged(isKey);

            if (isKey)
                focusContentView();
        };

        [getWindow() setRestorable:NO];
        [getWindow() setReleasedWhenClosed:NO];
        [getWindow() setTitle:Strings::toNSString(options.title)];
        [getWindow() setTitleVisibility:options.showTitle ? NSWindowTitleVisible
                                                          : NSWindowTitleHidden];
        [getWindow()
            setTitlebarAppearsTransparent:options.titlebarTransparent];
        [getWindow() setIgnoresMouseEvents:options.ignoresMouseEvents];

        if (@available(macOS 11.0, *))
        {
            [getWindow() setTitlebarSeparatorStyle:
                             options.showTitlebarSeparator
                                 ? NSTitlebarSeparatorStyleAutomatic
                                 : NSTitlebarSeparatorStyleNone];
        }

        if (options.backgroundColor)
        {
            const auto& c = *options.backgroundColor;
            [getWindow() setBackgroundColor:[NSColor colorWithSRGBRed:c.r
                                                                green:c.g
                                                                 blue:c.b
                                                                alpha:c.a]];
        }

        if (options.cornerRadius || options.transparentBackground)
        {
            [getWindow() setOpaque:NO];
            [getWindow() setBackgroundColor:[NSColor clearColor]];
        }

        if (options.minWidth > 0 || options.minHeight > 0)
            [getWindow() setContentMinSize:NSMakeSize(options.minWidth,
                                                      options.minHeight)];

        if (options.alwaysOnTop)
            [getWindow() setLevel:NSFloatingWindowLevel];

        applyCollectionBehavior();

        if (options.initialPosition)
        {
            [getWindow()
                setFrameTopLeftPoint:NSMakePoint(options.initialPosition->x,
                                                 primaryScreenTop()
                                                     - options.initialPosition
                                                           ->y)];
        }
        else
        {
            [getWindow() center];
        }

        containWithinVisibleFrame(options);

        [getWindow() setDelegate:(id<NSWindowDelegate>) delegate.get()];

        if (options.showInactive)
        {
            if (!eacp::Apps::getAppEnvironment().headless)
                [getWindow() orderFront:nil];
        }
        else
        {
            toFront();
        }

        if (options.trafficLightPosition)
            repositionTrafficLights(
                getWindow(),
                NSMakePoint(options.trafficLightPosition->x,
                            options.trafficLightPosition->y));

        applyApplicationIcon(options.applicationIcon());
    }

    void containWithinVisibleFrame(const WindowOptions& options)
    {
        NSWindow* window = getWindow();
        NSScreen* screen = window.screen != nil ? window.screen
                                                : NSScreen.mainScreen;

        if (screen == nil)
            return;

        auto visible = screen.visibleFrame;
        auto frame = window.frame;

        if (NSContainsRect(visible, frame))
            return;

        auto available = contentSizeForFrameSize(
            window,
            NSMakeSize(std::min(frame.size.width, visible.size.width),
                       std::min(frame.size.height, visible.size.height)));
        auto size = frameSizeForContentSize(
            window, fitWithin(options.effectiveSizeConstraint(), available));
        auto width = size.width;
        auto height = size.height;

        frame = NSMakeRect(NSMinX(visible) + (visible.size.width - width) / 2.0,
                           NSMinY(visible) + (visible.size.height - height) / 2.0,
                           width,
                           height);

        auto minSize = window.contentMinSize;
        auto content = [window contentRectForFrameRect:frame].size;
        [window setContentMinSize:NSMakeSize(std::min(minSize.width,
                                                      content.width),
                                             std::min(minSize.height,
                                                      content.height))];

        [window setFrame:frame display:NO];
    }

    static void applyApplicationIcon(const Image& image)
    {
        if (auto* icon = toNSImage(image))
        {
            [NSApp setApplicationIconImage:icon];
            return;
        }

        if (eacp::Apps::getAppEnvironment().headless)
            return;

        NSString* iconFile = [NSBundle.mainBundle
            objectForInfoDictionaryKey:@"CFBundleIconFile"];

        if (iconFile.length == 0)
            LOG_ONCE("This app has no icon: set one with eacp_set_app_icon in "
                "CMake, or provide WindowOptions::applicationIcon for a "
                "dynamic one. The Dock and Finder show the generic icon.");
    }

    void toFront()
    {
        if (eacp::Apps::getAppEnvironment().headless)
            return;

        [getWindow() makeKeyAndOrderFront:nil];

        if (Threads::Detail::isAppLaunching())
        {
            activateOnceLaunchHasSettled();
            return;
        }

        if (! NSApp.active)
            [getWindow() orderFrontRegardless];

        ensureAppBecomesActive();
    }

    void setTitle(const std::string& title)
    {
        [getWindow() setTitle:Strings::toNSString(title)];
    }

    void setContentView(View& view)
    {
        contentView = &view;

        auto v = (NSView*) view.getHandle();
        [getWindow() setContentView:v];
        [v setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];

        if ([getWindow() isKeyWindow])
            focusContentView();

        if (opts.cornerRadius)
        {
            v.wantsLayer = YES;
            v.layer.cornerRadius = *opts.cornerRadius;
            v.layer.masksToBounds = YES;
        }
    }

    void applyCollectionBehavior()
    {
        auto behavior = [getWindow() collectionBehavior];

        if (opts.visibleOnAllWorkspaces)
        {
            behavior |= NSWindowCollectionBehaviorCanJoinAllSpaces
                        | NSWindowCollectionBehaviorFullScreenAuxiliary;
        }
        else if (!opts.effectiveAllowsFullScreen())
        {
            behavior &= ~(NSWindowCollectionBehaviorFullScreenPrimary
                          | NSWindowCollectionBehaviorFullScreenAuxiliary);
            behavior |= NSWindowCollectionBehaviorFullScreenNone;
        }

        [getWindow() setCollectionBehavior:behavior];
    }

    void setVisible(bool visible)
    {
        if (eacp::Apps::getAppEnvironment().headless)
            return;

        if (!visible)
        {
            [getWindow() orderOut:nil];
            getWindow().contentView.hidden = YES;
            return;
        }

        getWindow().contentView.hidden = NO;

        if (opts.alwaysOnTop)
            [getWindow() setLevel:NSFloatingWindowLevel];

        applyCollectionBehavior();

        if (opts.showInactive)
            [getWindow() orderFront:nil];
        else
            [getWindow() makeKeyAndOrderFront:nil];
    }

    void minimize()
    {
        if (eacp::Apps::getAppEnvironment().headless)
            return;

        [getWindow() miniaturize:nil];
    }

    void toggleMaximize()
    {
        if (eacp::Apps::getAppEnvironment().headless)
            return;

        [getWindow() zoom:nil];
    }

    void setFullScreen(bool shouldBeFullScreen)
    {
        if (eacp::Apps::getAppEnvironment().headless || !takesFullScreen())
            return;

        Threads::callAsync(
            [weak = std::weak_ptr<Native*>(lifetime), shouldBeFullScreen]
            {
                if (auto native = weak.lock())
                    (*native)->applyFullScreen(shouldBeFullScreen);
            });
    }

    void applyFullScreen(bool shouldBeFullScreen)
    {
        if (isFullScreen() != shouldBeFullScreen)
            [getWindow() toggleFullScreen:nil];
    }

    bool isFullScreen() const
    {
        return ([getWindow() styleMask] & NSWindowStyleMaskFullScreen) != 0;
    }

    bool takesFullScreen() const
    {
        auto denials = NSWindowCollectionBehaviorFullScreenNone
                       | NSWindowCollectionBehaviorFullScreenAuxiliary;

        return ([getWindow() collectionBehavior] & denials) == 0;
    }

    NSWindow* getWindow() { return handle.get(); }
    NSWindow* getWindow() const { return const_cast<NSWindow*>(handle.get()); }

    void setMouseLocked(bool locked)
    {
        if (mouseLockIntent == locked)
            return;

        mouseLockIntent = locked;

        if (locked && [getWindow() isKeyWindow])
            engageMouseLock();
        else if (!locked)
            disengageMouseLock();
    }

    void focusContentView()
    {
        if (contentView == nullptr)
            return;

        auto* target = (NSView*) contentView->nativeFocusTarget();
        if (target == nil)
            return;

        id current = [getWindow() firstResponder];
        if ([current isKindOfClass:[NSView class]]
            && [(NSView*) current isDescendantOf:target])
            return;

        [getWindow() makeFirstResponder:target];
    }

    void keyStateChanged(bool isKey)
    {
        if (!mouseLockIntent)
            return;

        if (isKey)
            engageMouseLock();
        else
            disengageMouseLock();
    }

    void engageMouseLock()
    {
        if (mouseLockEngaged)
            return;

        mouseLockEngaged = true;
        [getWindow() setAcceptsMouseMovedEvents:YES];
        CGAssociateMouseAndMouseCursorPosition(false);
        warpCursorToWindowCenter();
        [NSCursor hide];
    }

    void disengageMouseLock()
    {
        if (!mouseLockEngaged)
            return;

        mouseLockEngaged = false;
        CGAssociateMouseAndMouseCursorPosition(true);
        [NSCursor unhide];
    }

    void warpCursorToWindowCenter()
    {
        auto content =
            [getWindow() contentRectForFrameRect:[getWindow() frame]];
        auto center = NSMakePoint(NSMidX(content), NSMidY(content));

        auto primaryHeight = NSMaxY([[NSScreen screens] firstObject].frame);
        CGWarpMouseCursorPosition(
            CGPointMake(center.x, primaryHeight - center.y));
        detail::cursorWasWarped = true;
    }

    ~Native()
    {
        disengageMouseLock();
        [handle.get() setDelegate:nil];
        [handle.get() close];
    }

    WindowOptions opts;
    ObjC::Ptr<NSWindow> handle;
    ObjC::Ptr<NSObject> delegate;
    View* contentView = nullptr;
    bool mouseLockIntent = false;
    bool mouseLockEngaged = false;
    std::shared_ptr<Native*> lifetime = std::make_shared<Native*>(this);
};

Window::Window(const WindowOptions& optionsToUse)
    : options(optionsToUse)
    , impl(options, events)
{
}

void Window::setTitle(const std::string& title)
{
    impl->setTitle(title);
}

void Window::setContentView(View& view)
{
    contentLink.attach(&view, this);
    impl->setContentView(view);
}

void Window::toFront()
{
    impl->toFront();
}

void Window::setVisible(bool visible)
{
    impl->setVisible(visible);
}

bool Window::isVisible()
{
    return [impl->getWindow() isVisible];
}

void Window::minimize()
{
    impl->minimize();
}

void Window::toggleMaximize()
{
    impl->toggleMaximize();
}

void Window::setFullScreen(bool shouldBeFullScreen)
{
    impl->setFullScreen(shouldBeFullScreen);
}

bool Window::isFullScreen() const
{
    return impl->isFullScreen();
}

void* Window::getHandle()
{
    return impl->getWindow();
}

void* Window::getContentViewHandle()
{
    return [impl->getWindow() contentView];
}

Window::~Window() = default;

void Window::setMouseLocked(bool locked)
{
    impl->setMouseLocked(locked);
}

Point Window::getPosition() const
{
    return toScreenPoint([impl->getWindow() frame]);
}

void Window::setPosition(Point position)
{
    [impl->getWindow()
        setFrameTopLeftPoint:NSMakePoint(position.x,
                                         primaryScreenTop() - position.y)];
}

Point Window::getSize() const
{
    return currentContentSize(impl->getWindow());
}

void Window::setSize(Point size)
{
    if (impl->isFullScreen())
        return;

    NSWindow* window = impl->getWindow();
    auto frame = window.frame;
    auto newSize =
        frameSizeForContentSize(window, options.effectiveSize(size));

    frame.origin.y = NSMaxY(frame) - newSize.height;
    frame.size = newSize;

    [window setFrame:frame display:YES];
}

bool Window::isMouseLocked() const
{
    return impl->mouseLockIntent;
}

bool Window::isKeyPressed(uint16_t virtualKeyCode) const
{
    return Keyboard::isKeyPressed(virtualKeyCode);
}

ModifierKeys Window::getModifiers() const
{
    return Keyboard::getModifiers();
}

bool isFrameworkWindow(NSWindow* window)
{
    if (window == nil)
        return false;

    return [(id) window.delegate isKindOfClass:getWindowDelegateClass()]
           || isFrameworkNativeView(window.contentView);
}

} // namespace eacp::Graphics
