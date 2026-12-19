#import <WebKit/WebKit.h>
#import <Foundation/Foundation.h>
#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#endif
#include "MessageOrigin.h"
#include "Snapshot-Apple.h"
#include "WebView.h"
#include "WebViewPlatform-Apple.h"
#include "StreamingRange.h"
#include <algorithm>

#include <eacp/Core/ObjC/RuntimeClass.h>
#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Graphics/Primitives/GraphicUtils.h>
#if !TARGET_OS_IPHONE
#include <eacp/Graphics/Window/KeyForwarding-macOS.h>
#endif
#include <atomic>

namespace
{
using eacp::Strings::toStdString;

std::string errorDescription(NSError* error)
{
    auto text = toStdString(error);
    return text.empty() ? "Unknown error" : text;
}

void setWebViewInspectable(WKWebView* webView, bool inspectable)
{
    if (@available(macOS 13.3, iOS 16.4, *))
    {
        if ([webView respondsToSelector:@selector(setInspectable:)])
            webView.inspectable = inspectable;
    }
}

bool isWebViewInspectable(WKWebView* webView)
{
    if (@available(macOS 13.3, iOS 16.4, *))
    {
        if ([webView respondsToSelector:@selector(isInspectable)])
            return webView.inspectable;
    }

    return false;
}

#if !TARGET_OS_IPHONE
void setWebViewUnderPageBackground(WKWebView* webView, NSColor* color)
{
    if (@available(macOS 12.0, *))
    {
        if ([webView respondsToSelector:@selector(setUnderPageBackgroundColor:)])
            webView.underPageBackgroundColor = color;
    }
}
#endif
} // namespace

#if EACP_WEBVIEW_PRIVATE_MEDIA_CAPTURE_SPI
// Mirrors WebKit's private enum; the bit values are ABI.
typedef NS_OPTIONS(NSUInteger, _WKCaptureDevices) {
    _WKCaptureDeviceMicrophone = 1 << 0,
    _WKCaptureDeviceCamera = 1 << 1,
    _WKCaptureDeviceDisplay = 1 << 2,
};
#endif

namespace eacp::Graphics
{
class WebView;
}

using MessageHandlerMap =
    std::unordered_map<std::string, std::function<void(const std::string&)>>;

NSString* const inlineDocumentURL = @"about:blank";

namespace
{
// Created with the delegate instance and deleted in its dealloc.
struct WebViewDelegateState
{
    std::weak_ptr<eacp::Graphics::WebView::Native> nativeWeak;
    MessageHandlerMap* messageHandlers = nullptr;

    // Owned by the Native beside messageHandlers and cut with it.
    eacp::Graphics::detail::MessageOriginPolicy* originPolicy = nullptr;
    WKWebView* ownWebView = nil;

    // Main thread only.
    std::unordered_map<const void*, std::string> downloadDestinations;
};

WebViewDelegateState* getWebViewDelegateState(id self)
{
    return (WebViewDelegateState*) eacp::ObjC::getIvar<void*>(self, "state");
}

// Returns a +1 (alloc'd) instance.
NSObject* createWebViewDelegate();

// buffer is filled on a background queue and read on the main thread, one
// chunk at a time, never concurrently.
struct StreamContext
{
    eacp::Graphics::StreamingResource resource;
    eacp::Graphics::RangeSize nextReadOffset = 0;
    eacp::Graphics::RangeSize bytesLeftToDeliver = 0;
    eacp::Graphics::Bytes buffer;
};

constexpr int streamChunkSize = 256 * 1024;

struct ResourceSchemeHandlerState
{
    eacp::Graphics::ResourceProvider provider;
    eacp::Graphics::StreamingProvider streamingProvider;
    // Main thread only; a flag set to false stops further delivery.
    std::unordered_map<const void*, std::shared_ptr<std::atomic<bool>>>
        streamingTasks;
};

ResourceSchemeHandlerState* getSchemeHandlerState(id self)
{
    return (ResourceSchemeHandlerState*) eacp::ObjC::getIvar<void*>(self,
                                                                    "state");
}

NSObject* createResourceSchemeHandler();
} // namespace


namespace eacp::Graphics
{
struct WebView::PopupInit
{
    WKWebViewConfiguration* configuration = nil;
    bool inspectable = false;
    bool promptForMediaCapture = false;
    detail::MessageOriginPolicy originPolicy;
};

struct WebView::Native
{
    Native(WebView& ownerToUse, Options options)
        : owner(ownerToUse)
        , originPolicy(options)
    {
        delegate = createWebViewDelegate();
        getWebViewDelegateState(delegate.get())->messageHandlers =
            &messageHandlers;
        getWebViewDelegateState(delegate.get())->originPolicy = &originPolicy;

        config = [[WKWebViewConfiguration alloc] init];

        if (options.ephemeralSession)
        {
            config.get().websiteDataStore =
                [WKWebsiteDataStore nonPersistentDataStore];
        }

        if (options.debugConsole)
        {
            [config.get().preferences setValue:@YES
                                        forKey:@"developerExtrasEnabled"];
        }

        for (auto& [scheme, provider]: options.schemes)
        {
            auto handler = ObjC::Ptr {createResourceSchemeHandler()};
            getSchemeHandlerState(handler.get())->provider = std::move(provider);
            [config.get()
                setURLSchemeHandler:(id<WKURLSchemeHandler>) handler.get()
                       forURLScheme:Strings::toNSString(scheme)];
            schemeHandlers.push_back(handler);
        }

        for (auto& [scheme, streamingProvider]: options.streamingSchemes)
        {
            auto handler = ObjC::Ptr {createResourceSchemeHandler()};
            getSchemeHandlerState(handler.get())->streamingProvider =
                std::move(streamingProvider);
            [config.get()
                setURLSchemeHandler:(id<WKURLSchemeHandler>) handler.get()
                       forURLScheme:Strings::toNSString(scheme)];
            schemeHandlers.push_back(handler);
        }

        webView = detail::createWebView(
            config.get(),
            detail::WebKitOptions {
              .acceptFirstMouse = options.acceptFirstMouse,
              .defaultContextMenu = options.defaultContextMenu
            }
        );
        getWebViewDelegateState(delegate.get())->ownWebView = webView.get();

        if (options.transparentBackground)
        {
#if TARGET_OS_IPHONE
            webView.get().opaque = NO;
            webView.get().backgroundColor = UIColor.clearColor;
            webView.get().scrollView.backgroundColor = UIColor.clearColor;
#else
            [webView.get() setValue:@NO forKey:@"drawsBackground"];
            webView.get().wantsLayer = YES;
            webView.get().layer.backgroundColor = NSColor.clearColor.CGColor;
            setWebViewUnderPageBackground(webView.get(), NSColor.clearColor);
#endif
        }

        if (! options.userAgent.empty())
            webView.get().customUserAgent = Strings::toNSString(options.userAgent);

        loadDeclinedPopupsInline = options.loadDeclinedPopupsInline;
        promptForMediaCapture = options.promptForMediaCapture;

        detail::setFileDragStartedCallback(
            webView.get(),
            [this] { owner.onFileDragStarted(); });

        webView.get().navigationDelegate =
            (id<WKNavigationDelegate>) delegate.get();
        webView.get().UIDelegate = (id<WKUIDelegate>) delegate.get();

        [webView.get() addObserver:delegate.get()
                        forKeyPath:@"title"
                           options:NSKeyValueObservingOptionNew
                           context:nullptr];
        observingTitle = true;

        if (options.debugConsole)
            setWebViewInspectable(webView.get(), true);
    }

    Native(WebView& ownerToUse, WebView::PopupInit init)
        : owner(ownerToUse)
        , originPolicy(std::move(init.originPolicy))
    {
        delegate = createWebViewDelegate();
        getWebViewDelegateState(delegate.get())->messageHandlers =
            &messageHandlers;
        getWebViewDelegateState(delegate.get())->originPolicy = &originPolicy;

        config = ObjC::Ptr {init.configuration, ObjC::RetainMode {}};

        auto rect = CGRectMake(0, 0, 100, 100);
        webView = [[WKWebView alloc] initWithFrame:rect configuration:config.get()];
        getWebViewDelegateState(delegate.get())->ownWebView = webView.get();
        webView.get().navigationDelegate =
            (id<WKNavigationDelegate>) delegate.get();
        webView.get().UIDelegate = (id<WKUIDelegate>) delegate.get();

        [webView.get() addObserver:delegate.get()
                        forKeyPath:@"title"
                           options:NSKeyValueObservingOptionNew
                           context:nullptr];
        observingTitle = true;

        promptForMediaCapture = init.promptForMediaCapture;

        if (init.inspectable)
            setWebViewInspectable(webView.get(), true);
    }
    ~Native()
    {
        auto controller = config.get().userContentController;

        for (auto& [name, _]: messageHandlers)
        {
            [controller removeScriptMessageHandlerForName:Strings::toNSString(name)];
        }

        getWebViewDelegateState(delegate.get())->messageHandlers = nullptr;
        getWebViewDelegateState(delegate.get())->originPolicy = nullptr;
        getWebViewDelegateState(delegate.get())->ownWebView = nil;

        if (observingTitle)
            [webView.get() removeObserver:delegate.get() forKeyPath:@"title"];

        webView.get().navigationDelegate = nil;
        webView.get().UIDelegate = nil;
    }

    void attachToParentView()
    {
        auto* parentHandle = owner.getHandle();

        if (parentHandle != nullptr)
            detail::attachWKWebViewToParent(webView.get(), parentHandle);
    }
    void updateFrame()
    {
        auto bounds = owner.getLocalBounds();
        webView.get().frame = toCGRect(bounds);
    }

    void reloadAfterContentProcessExit()
    {
        auto* url = webView.get().URL.absoluteString;

        if (inlineHtml && [url isEqualToString:inlineDocumentURL])
            [webView.get() loadHTMLString:Strings::toNSString(*inlineHtml) baseURL:nil];
        else
            [webView.get() reload];
    }

    ObjC::Ptr<WKWebView> webView;
    ObjC::Ptr<NSObject> delegate;
    ObjC::Ptr<WKWebViewConfiguration> config;
    Vector<ObjC::Ptr<NSObject>> schemeHandlers;
    MessageHandlerMap messageHandlers;
    WebView& owner;
    detail::MessageOriginPolicy originPolicy;
#if !TARGET_OS_IPHONE
    EmbedderKeyForwarder keyForwarder {owner};
#endif
    std::optional<std::string> inlineHtml;
    double zoomLevel = 1.0;
    bool observingTitle = false;
    bool loadDeclinedPopupsInline = true;
    bool promptForMediaCapture = false;
};

struct WebViewNativeAccess
{
    static OwningPointer<WebView>
        makePopup(WKWebViewConfiguration* configuration,
                  bool inspectable,
                  bool promptForMediaCapture,
                  detail::MessageOriginPolicy originPolicy)
    {
        auto init = WebView::PopupInit {configuration,
                                        inspectable,
                                        promptForMediaCapture,
                                        std::move(originPolicy)};
        return OwningPointer<WebView> {new WebView {init}};
    }

    static WKWebView* wkWebViewOf(WebView& popup)
    {
        return popup.impl != nullptr ? popup.impl->webView.get() : nil;
    }
};

} // namespace eacp::Graphics

namespace
{
void webViewDelegateDidStartNavigation(id self,
                                       SEL,
                                       WKWebView* webView,
                                       WKNavigation*)
{
    auto url = toStdString(webView.URL.absoluteString);
    eacp::Threads::callAsync(
        [weak = getWebViewDelegateState(self)->nativeWeak, url]()
        {
            if (auto native = weak.lock())
                native->owner.onNavigationStarted(url);
        });
}

void webViewDelegateDidFinishNavigation(id self,
                                        SEL,
                                        WKWebView* webView,
                                        WKNavigation*)
{
    auto url = toStdString(webView.URL.absoluteString);
    eacp::Threads::callAsync(
        [weak = getWebViewDelegateState(self)->nativeWeak, url]()
        {
            if (auto native = weak.lock())
                native->owner.onNavigationFinished(url);
        });
}

void webViewDelegateDidFailProvisionalNavigation(
    id self, SEL, WKWebView*, WKNavigation*, NSError* error)
{
    auto errorStr = errorDescription(error);
    eacp::Threads::callAsync(
        [weak = getWebViewDelegateState(self)->nativeWeak, errorStr]()
        {
            if (auto native = weak.lock())
                native->owner.onNavigationFailed(errorStr);
        });
}

void webViewDelegateDidFailNavigation(
    id self, SEL, WKWebView*, WKNavigation*, NSError* error)
{
    auto errorStr = errorDescription(error);
    eacp::Threads::callAsync(
        [weak = getWebViewDelegateState(self)->nativeWeak, errorStr]()
        {
            if (auto native = weak.lock())
                native->owner.onNavigationFailed(errorStr);
        });
}

void webViewDelegateWebContentProcessDidTerminate(id self, SEL, WKWebView*)
{
    if (auto native = getWebViewDelegateState(self)->nativeWeak.lock())
        native->reloadAfterContentProcessExit();
}

void webViewDelegateObserveValue(id self,
                                 SEL,
                                 NSString* keyPath,
                                 id object,
                                 NSDictionary<NSKeyValueChangeKey, id>*,
                                 void*)
{
    if (! [keyPath isEqualToString:@"title"])
        return;

    auto* webView = (WKWebView*) object;
    auto title = toStdString(webView.title);
    eacp::Threads::callAsync(
        [weak = getWebViewDelegateState(self)->nativeWeak, title]()
        {
            if (auto native = weak.lock())
                native->owner.onTitleChanged(title);
        });
}

WKWebView* webViewDelegateCreateWebView(id self,
                                        SEL,
                                        WKWebView* webView,
                                        WKWebViewConfiguration* configuration,
                                        WKNavigationAction* navigationAction,
                                        WKWindowFeatures*)
{
    auto url = toStdString(navigationAction.request.URL.absoluteString);

    auto inspectable = isWebViewInspectable(webView);

    auto native = getWebViewDelegateState(self)->nativeWeak.lock();
    if (! native)
        return nil;

    auto popup = eacp::Graphics::WebViewNativeAccess::makePopup(
        configuration,
        inspectable,
        native->promptForMediaCapture,
        native->originPolicy.forPopup());
    auto* popupWKWebView = eacp::Graphics::WebViewNativeAccess::wkWebViewOf(*popup);

    if (native->owner.onNewWindowRequested(std::move(popup), url))
        return popupWKWebView;

    if (native->loadDeclinedPopupsInline && navigationAction.targetFrame == nil)
        [webView loadRequest:navigationAction.request];

    return nil;
}

void webViewDelegateDidClose(id self, SEL, WKWebView*)
{
    eacp::Threads::callAsync(
        [weak = getWebViewDelegateState(self)->nativeWeak]()
        {
            if (auto native = weak.lock())
                native->owner.onClose();
        });
}

void openURLExternally(NSURL* url)
{
#if TARGET_OS_IPHONE
    [UIApplication.sharedApplication openURL:url
                                     options:@{}
                           completionHandler:nil];
#else
    [NSWorkspace.sharedWorkspace openURL:url];
#endif
}

void webViewDelegateDecidePolicyForNavigationAction(
    id,
    SEL,
    WKWebView* webView,
    WKNavigationAction* action,
    void (^handler)(WKNavigationActionPolicy))
{
    if (@available(macOS 11.3, iOS 14.5, *))
    {
        if (action.shouldPerformDownload)
        {
            handler(WKNavigationActionPolicyDownload);
            return;
        }
    }

    auto* scheme = action.request.URL.scheme;
    auto webKitHandles = scheme == nil || [WKWebView handlesURLScheme:scheme];
    auto belongsToOS =
        ! webKitHandles
        && [webView.configuration urlSchemeHandlerForURLScheme:scheme] == nil;

    if (belongsToOS)
    {
        openURLExternally(action.request.URL);
        handler(WKNavigationActionPolicyCancel);
        return;
    }

    handler(WKNavigationActionPolicyAllow);
}

void webViewDelegateDecidePolicyForNavigationResponse(
    id,
    SEL,
    WKWebView*,
    WKNavigationResponse* response,
    void (^handler)(WKNavigationResponsePolicy))
{
    if (!response.canShowMIMEType)
    {
        if (@available(macOS 11.3, iOS 14.5, *))
        {
            handler(WKNavigationResponsePolicyDownload);
            return;
        }

        handler(WKNavigationResponsePolicyCancel);
        return;
    }

    handler(WKNavigationResponsePolicyAllow);
}

NSURL* uniqueDownloadDestination(NSString* suggestedFilename)
{
    auto* fileManager = NSFileManager.defaultManager;
    auto* directory = [fileManager URLsForDirectory:NSDownloadsDirectory
                                          inDomains:NSUserDomainMask]
                          .firstObject;

    if (directory == nil)
        return nil;

    auto* name = suggestedFilename.length > 0 ? suggestedFilename : @"download";
    auto* candidate = [directory URLByAppendingPathComponent:name];
    auto* base = name.stringByDeletingPathExtension;
    auto* extension = name.pathExtension;

    for (auto counter = 2; [fileManager fileExistsAtPath:candidate.path];
         ++counter)
    {
        auto* numbered =
            extension.length > 0
                ? [NSString stringWithFormat:@"%@-%d.%@", base, counter, extension]
                : [NSString stringWithFormat:@"%@-%d", base, counter];
        candidate = [directory URLByAppendingPathComponent:numbered];
    }

    return candidate;
}

void reportDownloadFailure(id self, const std::string& error)
{
    eacp::Threads::callAsync(
        [weak = getWebViewDelegateState(self)->nativeWeak, error]()
        {
            if (auto native = weak.lock())
                native->owner.onDownloadFailed(error);
        });
}

API_AVAILABLE(macos(11.3), ios(14.5))
void webViewDelegateNavigationActionDidBecomeDownload(
    id self, SEL, WKWebView*, WKNavigationAction*, WKDownload* download)
{
    download.delegate = (id<WKDownloadDelegate>) self;
}

API_AVAILABLE(macos(11.3), ios(14.5))
void webViewDelegateNavigationResponseDidBecomeDownload(
    id self, SEL, WKWebView*, WKNavigationResponse*, WKDownload* download)
{
    download.delegate = (id<WKDownloadDelegate>) self;
}

API_AVAILABLE(macos(11.3), ios(14.5))
void webViewDelegateDecideDownloadDestination(id self,
                                              SEL,
                                              WKDownload* download,
                                              NSURLResponse*,
                                              NSString* suggestedFilename,
                                              void (^handler)(NSURL*))
{
    auto* destination = uniqueDownloadDestination(suggestedFilename);

    if (destination == nil)
    {
        reportDownloadFailure(self, "No downloads directory available");
        handler(nil);
        return;
    }

    getWebViewDelegateState(self)
        ->downloadDestinations[(__bridge const void*) download] =
        toStdString(destination.path);
    handler(destination);
}

API_AVAILABLE(macos(11.3), ios(14.5))
void webViewDelegateDownloadDidFinish(id self, SEL, WKDownload* download)
{
    auto* state = getWebViewDelegateState(self);
    auto it = state->downloadDestinations.find((__bridge const void*) download);

    if (it == state->downloadDestinations.end())
        return;

    auto path = it->second;
    state->downloadDestinations.erase(it);

    eacp::Threads::callAsync(
        [weak = state->nativeWeak, path]()
        {
            if (auto native = weak.lock())
                native->owner.onDownloadFinished(path);
        });
}

API_AVAILABLE(macos(11.3), ios(14.5))
void webViewDelegateDownloadDidFail(
    id self, SEL, WKDownload* download, NSError* error, NSData*)
{
    auto* state = getWebViewDelegateState(self);
    auto it = state->downloadDestinations.find((__bridge const void*) download);

    if (it == state->downloadDestinations.end())
        return;

    state->downloadDestinations.erase(it);
    reportDownloadFailure(self, errorDescription(error));
}

API_AVAILABLE(macos(12.0), ios(15.0))
void webViewDelegateRequestMediaCapture(
    id self,
    SEL,
    WKWebView*,
    WKSecurityOrigin*,
    WKFrameInfo*,
    WKMediaCaptureType,
    void (^handler)(WKPermissionDecision decision))
{
    auto native = getWebViewDelegateState(self)->nativeWeak.lock();

    if (native && native->promptForMediaCapture)
    {
        handler(WKPermissionDecisionPrompt);
        return;
    }

    handler(WKPermissionDecisionGrant);
}

#if EACP_WEBVIEW_PRIVATE_MEDIA_CAPTURE_SPI
void webViewDelegateRequestUserMediaSPI(id self,
                                        SEL,
                                        WKWebView*,
                                        _WKCaptureDevices,
                                        NSURL*,
                                        NSURL*,
                                        void (^handler)(BOOL authorized))
{
    auto native = getWebViewDelegateState(self)->nativeWeak.lock();
    handler(native && native->promptForMediaCapture ? NO : YES);
}
#endif

std::string senderOriginOf(WKFrameInfo* frame)
{
    auto* origin = frame.securityOrigin;
    return eacp::Graphics::detail::makeOrigin(
        toStdString(origin.protocol), toStdString(origin.host), (int) origin.port);
}

bool isInlineDocument(WKScriptMessage* message, WKWebView* ownWebView)
{
    auto* frame = message.frameInfo;
    auto url = toStdString(frame.request.URL.absoluteString);

    return frame.isMainFrame && message.webView == ownWebView
           && url == "about:blank" && frame.securityOrigin.protocol.length == 0;
}

bool isFromTrustedSender(WebViewDelegateState& state, WKScriptMessage* message)
{
    if (state.originPolicy == nullptr)
        return false;

    return state.originPolicy->admit(senderOriginOf(message.frameInfo),
                                     isInlineDocument(message, state.ownWebView));
}

void webViewDelegateDidReceiveScriptMessage(id self,
                                            SEL,
                                            WKUserContentController*,
                                            WKScriptMessage* message)
{
    auto* state = getWebViewDelegateState(self);
    auto* messageHandlers = state->messageHandlers;

    if (messageHandlers && isFromTrustedSender(*state, message))
    {
        auto name = toStdString(message.name);
        auto it = messageHandlers->find(name);
        if (it != messageHandlers->end())
        {
            std::string body;
            if ([message.body isKindOfClass:[NSString class]])
            {
                body = toStdString((NSString*) message.body);
            }
            else if ([NSJSONSerialization isValidJSONObject:message.body])
            {
                NSError* error = nil;
                NSData* data = [NSJSONSerialization dataWithJSONObject:message.body
                                                               options:0
                                                                 error:&error];
                if (data && !error)
                {
                    body = toStdString(data);
                }
            }

            // A retaining Ptr: a C++ lambda capturing a bare id retains nothing.
            eacp::Threads::callAsync(
                [delegate = eacp::ObjC::attachPtr<NSObject>((NSObject*) self),
                 name,
                 body]() mutable
                {
                    auto* handlers =
                        getWebViewDelegateState(delegate.get())->messageHandlers;

                    if (handlers == nullptr)
                        return;

                    auto found = handlers->find(name);

                    if (found != handlers->end())
                        found->second(body);
                });
        }
    }
}

void deallocWebViewDelegate(id self, SEL)
{
    delete getWebViewDelegateState(self);
    eacp::ObjC::sendSuper<void>(self, [NSObject class], @selector(dealloc));
}

Class getWebViewDelegateClass()
{
    static auto instance = []
    {
        auto builder =
            new eacp::ObjC::RuntimeClass<NSObject>("EacpWebViewDelegate");

        builder->addIvar<void*>("state");
        builder->addProtocol(@protocol(WKNavigationDelegate));
        builder->addProtocol(@protocol(WKScriptMessageHandler));
        builder->addProtocol(@protocol(WKUIDelegate));

        builder->addMethod(@selector(webView:didStartProvisionalNavigation:),
                           webViewDelegateDidStartNavigation);
        builder->addMethod(@selector(webView:didFinishNavigation:),
                           webViewDelegateDidFinishNavigation);
        builder->addMethod(
            @selector(webView:didFailProvisionalNavigation:withError:),
            webViewDelegateDidFailProvisionalNavigation);
        builder->addMethod(@selector(webView:didFailNavigation:withError:),
                           webViewDelegateDidFailNavigation);
        builder->addMethod(@selector(webViewWebContentProcessDidTerminate:),
                           webViewDelegateWebContentProcessDidTerminate);
        builder->addMethod(
            @selector(observeValueForKeyPath:ofObject:change:context:),
            webViewDelegateObserveValue);
        builder->addMethod(
            @selector(webView:
                createWebViewWithConfiguration:forNavigationAction:windowFeatures:),
            webViewDelegateCreateWebView);
        builder->addMethod(@selector(webViewDidClose:), webViewDelegateDidClose);

        builder->addMethod(
            @selector(webView:decidePolicyForNavigationAction:decisionHandler:),
            webViewDelegateDecidePolicyForNavigationAction);
        builder->addMethod(
            @selector(webView:decidePolicyForNavigationResponse:decisionHandler:),
            webViewDelegateDecidePolicyForNavigationResponse);

        if (@available(macOS 11.3, iOS 14.5, *))
        {
            builder->addProtocol(@protocol(WKDownloadDelegate));
            builder->addMethod(
                @selector(webView:navigationAction:didBecomeDownload:),
                webViewDelegateNavigationActionDidBecomeDownload);
            builder->addMethod(
                @selector(webView:navigationResponse:didBecomeDownload:),
                webViewDelegateNavigationResponseDidBecomeDownload);
            builder->addMethod(
                @selector(download:
                    decideDestinationUsingResponse:suggestedFilename
                                                  :completionHandler:),
                webViewDelegateDecideDownloadDestination);
            builder->addMethod(@selector(downloadDidFinish:),
                               webViewDelegateDownloadDidFinish);
            builder->addMethod(@selector(download:didFailWithError:resumeData:),
                               webViewDelegateDownloadDidFail);
        }

        if (@available(macOS 12.0, iOS 15.0, *))
            builder->addMethod(
                @selector(webView:
                    requestMediaCapturePermissionForOrigin:initiatedByFrame:type
                                                          :decisionHandler:),
                webViewDelegateRequestMediaCapture);

#if EACP_WEBVIEW_PRIVATE_MEDIA_CAPTURE_SPI
        builder->addMethod(
            @selector(_webView:
                requestUserMediaAuthorizationForDevices:url:mainFrameURL
                                                       :decisionHandler:),
            webViewDelegateRequestUserMediaSPI);
#endif

        builder->addMethod(
            @selector(userContentController:didReceiveScriptMessage:),
            webViewDelegateDidReceiveScriptMessage);
        builder->addMethod(@selector(dealloc), deallocWebViewDelegate);

        builder->registerClass();
        return builder;
    }();

    return instance->get();
}

NSObject* createWebViewDelegate()
{
    NSObject* delegate = [[getWebViewDelegateClass() alloc] init];
    eacp::ObjC::getIvar<void*>(delegate, "state") = new WebViewDelegateState();
    return delegate;
}
} // namespace

namespace
{
// Reads on a background queue; calls the task only on the main thread, while
// `live` holds.
void schemeHandlerPumpTask(id self,
                           id<WKURLSchemeTask> task,
                           std::shared_ptr<StreamContext> context,
                           std::shared_ptr<std::atomic<bool>> live)
{
    auto* key = (__bridge const void*) task;

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
      auto want = std::min<eacp::Graphics::RangeSize>(
          static_cast<eacp::Graphics::RangeSize>(context->buffer.size()),
          context->bytesLeftToDeliver);

      auto got = context->resource.read(
          context->nextReadOffset,
          eacp::Graphics::ByteSpan {context->buffer.data(), (int) want});

      dispatch_async(dispatch_get_main_queue(), ^{
        if (! live->load())
            return;

        if (got == 0)
        {
            [task didFinish];
            getSchemeHandlerState(self)->streamingTasks.erase(key);
            return;
        }

        auto* data = [NSData dataWithBytes:context->buffer.data()
                                    length:static_cast<NSUInteger>(got)];
        [task didReceiveData:data];

        context->nextReadOffset += got;
        context->bytesLeftToDeliver -= got;

        if (context->bytesLeftToDeliver == 0)
        {
            [task didFinish];
            getSchemeHandlerState(self)->streamingTasks.erase(key);
            return;
        }

        schemeHandlerPumpTask(self, task, context, live);
      });
    });
}

void schemeHandlerBeginStreamingTask(id self,
                                     id<WKURLSchemeTask> task,
                                     const std::string& url)
{
    auto resource = getSchemeHandlerState(self)->streamingProvider(url);

    if (!resource)
    {
        auto* error = [NSError errorWithDomain:NSURLErrorDomain
                                          code:NSURLErrorResourceUnavailable
                                      userInfo:nil];
        [task didFailWithError:error];
        return;
    }

    auto rangeHeader = std::string {};

    if (auto* value = [task.request valueForHTTPHeaderField:@"Range"])
        rangeHeader = toStdString(value);

    auto plan = eacp::Graphics::planStreamingResponse(rangeHeader, *resource);
    auto served = plan.served;

    auto* headers = [NSMutableDictionary dictionary];
    for (const auto& [name, value]: plan.headers)
        headers[eacp::Strings::toNSString(name)] = eacp::Strings::toNSString(value);

    auto* response = [[[NSHTTPURLResponse alloc] initWithURL:task.request.URL
                                                  statusCode:plan.statusCode
                                                 HTTPVersion:@"HTTP/1.1"
                                                headerFields:headers] autorelease];
    [task didReceiveResponse:response];

    if (!plan.hasBody)
    {
        [task didFinish];
        return;
    }

    auto context = std::make_shared<StreamContext>();
    context->resource = std::move(*resource);
    context->nextReadOffset = served.start;
    context->bytesLeftToDeliver = served.length;
    context->buffer.resize(streamChunkSize);

    auto live = std::make_shared<std::atomic<bool>>(true);
    getSchemeHandlerState(self)->streamingTasks[(__bridge const void*) task] =
        live;

    schemeHandlerPumpTask(self, task, context, live);
}

void schemeHandlerStartTask(id self,
                            SEL,
                            WKWebView*,
                            id<WKURLSchemeTask> urlSchemeTask)
{
    auto urlStr = toStdString(urlSchemeTask.request.URL.absoluteString);

    auto* state = getSchemeHandlerState(self);

    if (state->streamingProvider)
    {
        schemeHandlerBeginStreamingTask(self, urlSchemeTask, urlStr);
        return;
    }

    auto response = state->provider ? state->provider(urlStr) : std::nullopt;

    if (!response)
    {
        auto* error =
            [NSError errorWithDomain:NSURLErrorDomain
                                code:NSURLErrorResourceUnavailable
                            userInfo:nil];
        [urlSchemeTask didFailWithError:error];
        return;
    }

    auto* mime = eacp::Strings::toNSString(response->mimeType);
    auto* httpResponse = [[[NSHTTPURLResponse alloc]
        initWithURL:urlSchemeTask.request.URL
         statusCode:response->statusCode
        HTTPVersion:@"HTTP/1.1"
       headerFields:@{@"Content-Type": mime}] autorelease];

    [urlSchemeTask didReceiveResponse:httpResponse];

    auto* data = [NSData dataWithBytes:response->data.data()
                                length:response->data.size()];
    [urlSchemeTask didReceiveData:data];
    [urlSchemeTask didFinish];
}

void schemeHandlerStopTask(id self,
                           SEL,
                           WKWebView*,
                           id<WKURLSchemeTask> urlSchemeTask)
{
    auto& streamingTasks = getSchemeHandlerState(self)->streamingTasks;
    auto it = streamingTasks.find((__bridge const void*) urlSchemeTask);

    if (it != streamingTasks.end())
    {
        it->second->store(false);
        streamingTasks.erase(it);
    }
}

void deallocSchemeHandler(id self, SEL)
{
    delete getSchemeHandlerState(self);
    eacp::ObjC::sendSuper<void>(self, [NSObject class], @selector(dealloc));
}

Class getResourceSchemeHandlerClass()
{
    static auto instance = []
    {
        auto builder =
            new eacp::ObjC::RuntimeClass<NSObject>("EacpResourceSchemeHandler");

        builder->addIvar<void*>("state");
        builder->addProtocol(@protocol(WKURLSchemeHandler));

        builder->addMethod(@selector(webView:startURLSchemeTask:),
                           schemeHandlerStartTask);
        builder->addMethod(@selector(webView:stopURLSchemeTask:),
                           schemeHandlerStopTask);
        builder->addMethod(@selector(dealloc), deallocSchemeHandler);

        builder->registerClass();
        return builder;
    }();

    return instance->get();
}

NSObject* createResourceSchemeHandler()
{
    NSObject* handler = [[getResourceSchemeHandlerClass() alloc] init];
    eacp::ObjC::getIvar<void*>(handler, "state") =
        new ResourceSchemeHandlerState();
    return handler;
}
} // namespace

namespace eacp::Graphics
{
namespace detail
{
WKWebView* wkWebViewOf(WebView* view)
{
    return view != nullptr ? WebViewNativeAccess::wkWebViewOf(*view) : nil;
}
} // namespace detail

void WebView::initNative(Options options)
{
    auto forwardKeys = options.forwardUnhandledKeys;
    auto driveOffscreen = options.driveOffscreenAnimation;

    impl = std::make_shared<Native>(*this, std::move(options));
    getWebViewDelegateState(impl->delegate.get())->nativeWeak = impl;
    impl->attachToParentView();
    detail::registerWebView(this);

    if constexpr (Platform::isMac())
    {
        installWindowDragSupport();
        installWindowControlSupport();

        if (forwardKeys)
            installKeyEventSupport();
    }

    if (driveOffscreen)
        installOffscreenAnimationSupport();
}

WebView::WebView(PopupInit init)
{
    impl = std::make_shared<Native>(*this, init);
    getWebViewDelegateState(impl->delegate.get())->nativeWeak = impl;
    impl->attachToParentView();
    detail::registerWebView(this);
}

WebView::~WebView()
{
    detail::unregisterWebView(this);
    [impl->webView.get() removeFromSuperview];
}

void WebView::loadURL(const std::string& url)
{
    impl->inlineHtml.reset();
    auto* nsUrl = [NSURL URLWithString:Strings::toNSString(url)];
    auto* request = [NSURLRequest requestWithURL:nsUrl];
    [impl->webView.get() loadRequest:request];
}

void WebView::loadHTML(const std::string& html, const std::string& baseURL)
{
    auto* nsHtml = Strings::toNSString(html);
    NSURL* nsBaseURL = nil;
    if (!baseURL.empty())
    {
        nsBaseURL = [NSURL URLWithString:Strings::toNSString(baseURL)];
        impl->inlineHtml.reset();
    }
    else
    {
        impl->originPolicy.trustInlineDocument();
        impl->inlineHtml = html;
    }
    [impl->webView.get() loadHTMLString:nsHtml baseURL:nsBaseURL];
}

void WebView::goBack()
{
    [impl->webView.get() goBack];
}

void WebView::goForward()
{
    [impl->webView.get() goForward];
}

void WebView::reload()
{
    [impl->webView.get() reload];
}

void WebView::stopLoading()
{
    [impl->webView.get() stopLoading];
}

bool WebView::canGoBack() const
{
    return impl->webView.get().canGoBack;
}

bool WebView::canGoForward() const
{
    return impl->webView.get().canGoForward;
}

bool WebView::isLoading() const
{
    return impl->webView.get().isLoading;
}

std::string WebView::getURL() const
{
    auto* url = impl->webView.get().URL;

    if (url == nil)
        return "";

    return Strings::toStdString(url.absoluteString);
}

std::string WebView::getTitle() const
{
    auto* title = impl->webView.get().title;

    if (title == nil)
        return "";

    return Strings::toStdString(title);
}

void WebView::setZoom(double level)
{
    auto clamped = detail::clampZoom(level);
    detail::applyNativeZoom(impl->webView.get(), clamped, impl->zoomLevel);
}

double WebView::getZoom() const
{
    return detail::readNativeZoom(impl->webView.get(), impl->zoomLevel);
}

void WebView::focusContent()
{
#if TARGET_OS_IPHONE
    [impl->webView.get() becomeFirstResponder];
#else
    [impl->webView.get().window makeFirstResponder:impl->webView.get()];
#endif
}

WebView* WebView::focused()
{
    return detail::findFocusedWebView();
}

bool WebView::isRuntimeAvailable()
{
    return true;
}

void WebView::evaluateJavaScript(const std::string& script, const JSCallback& callback)
{
    Threads::assertMainThread();

    auto* nsScript = Strings::toNSString(script);

    if (callback == nullptr)
    {
        [impl->webView.get() evaluateJavaScript:nsScript completionHandler:nil];
        return;
    }

    // A block captures a C++ reference as a reference; `callback` may be a
    // caller's temporary.
    auto ownedCallback = callback;

    [impl->webView.get()
        evaluateJavaScript:nsScript
         completionHandler:^(id result, NSError* error) {
           std::string resultStr;
           std::string errorStr;

           if (error != nil)
           {
               errorStr = errorDescription(error);
           }
           else if (result != nil)
           {
               if ([result isKindOfClass:[NSString class]])
               {
                   resultStr = Strings::toStdString((NSString*) result);
               }
               else if ([result isKindOfClass:[NSNumber class]])
               {
                   resultStr = Strings::toStdString([result stringValue]);
               }
               else
               {
                   NSError* jsonError = nil;
                   NSData* data =
                       [NSJSONSerialization dataWithJSONObject:result
                                                       options:0
                                                         error:&jsonError];
                   if (data && !jsonError)
                   {
                       resultStr = Strings::toStdString(data);
                   }
               }
           }

           eacp::Threads::callAsync([ownedCallback, resultStr, errorStr]()
                                    { ownedCallback(resultStr, errorStr); });
         }];
}

void WebView::takeSnapshot(SnapshotCallback callback)
{
    if (callback == nullptr)
        return;

    detail::takeAppleSnapshot(impl->webView.get(),
                              detail::withSnapshotDeadline(std::move(callback)));
}

void WebView::addScriptMessageHandler(
    const std::string& name, const MessageFunc& handler)
{
    const auto alreadyRouted = impl->messageHandlers.contains(name);

    impl->messageHandlers[name] = handler;

    if (alreadyRouted)
        return;

    auto* controller = impl->config.get().userContentController;
    auto* nsName = Strings::toNSString(name);
    [controller
        addScriptMessageHandler:(id<WKScriptMessageHandler>) impl->delegate.get()
                           name:nsName];
}

void WebView::removeScriptMessageHandler(const std::string& name)
{
    impl->messageHandlers.erase(name);

    auto* controller = impl->config.get().userContentController;
    [controller removeScriptMessageHandlerForName:Strings::toNSString(name)];
}

void WebView::addUserScript(const std::string& source, bool atDocumentStart)
{
    auto* controller = impl->config.get().userContentController;
    auto injectionTime = atDocumentStart ? WKUserScriptInjectionTimeAtDocumentStart
                                         : WKUserScriptInjectionTimeAtDocumentEnd;

    auto* userScript = [[WKUserScript alloc]
          initWithSource:Strings::toNSString(source)
           injectionTime:injectionTime
        forMainFrameOnly:YES];

    [controller addUserScript:userScript];
}

void WebView::armFileDrag(const Vector<std::string>& paths)
{
    detail::armFileDrag(impl->webView.get(), paths);
}

void WebView::armWindowDrag()
{
    detail::armWindowDrag(impl->webView.get());
}

void WebView::performWindowControl(const std::string& action)
{
    detail::performWindowControl(impl->webView.get(), action);
}

void WebView::installKeyEventSupport()
{
#if !TARGET_OS_IPHONE
    auto shim = ResEmbed::get("key-events.js", "EacpWebView");
    if (!shim)
        throw std::runtime_error(
            "eacp-webview: embedded key-events.js resource not found");

    addUserScript(shim.toString(), true);

    // The page posts "<down|up>:<0|1>:...", 1 meaning it consumed the key.
    addScriptMessageHandler("__eacpKeyEvent",
                            [this](const std::string& message)
                            {
                                auto first = message.find(':');
                                if (first == std::string::npos)
                                    return;

                                auto isDown =
                                    message.compare(0, first, "down") == 0;

                                auto second = message.find(':', first + 1);
                                auto count = second == std::string::npos
                                                 ? std::string::npos
                                                 : second - (first + 1);
                                auto consumed =
                                    message.substr(first + 1, count) == "1";

                                detail::reportKeyVerdict(impl->webView.get(),
                                                         isDown,
                                                         consumed);
                            });

    detail::setUnhandledKeyCallback(
        impl->webView.get(),
        [this](NSEvent* event, bool isDown)
        {
            auto key = nativeKeyEventFrom(event);
            key.key.type = isDown ? KeyEventType::Down : KeyEventType::Up;

            impl->keyForwarder.forwardUnpaired(
                key,
                [this](const KeyEvent& unhandled)
                { return onUnhandledKeyEvent && onUnhandledKeyEvent(unhandled); });
        });
#endif
}

void WebView::resized()
{
    View::resized();
    impl->updateFrame();
}

void* WebView::nativeFocusTarget()
{
    if (impl != nullptr && impl->webView.get() != nil)
        return impl->webView.get();

    return View::nativeFocusTarget();
}

void WebView::mouseDown(const MouseEvent&) {}
void WebView::mouseUp(const MouseEvent&) {}
void WebView::mouseDragged(const MouseEvent&) {}
void WebView::mouseMoved(const MouseEvent&) {}
void WebView::mouseExited(const MouseEvent&) {}
void WebView::mouseWheel(const MouseEvent&) {}

bool WebView::fileDragEnter(const Vector<std::string>&, Point)
{
    return false;
}

bool WebView::fileDragMove(const Vector<std::string>&, Point)
{
    return false;
}

void WebView::fileDragExit() {}
void WebView::filesDropped(const Vector<std::string>&, Point) {}

void WebView::hostWindowMoved() {}
void WebView::hostWindowVisibilityChanged(bool) {}

void WebView::visibilityChanged(bool) {}
} // namespace eacp::Graphics
