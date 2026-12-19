#pragma once

#include "WebView.h"
#include "WebViewDetail.h"

@class WKWebView;
@class WKWebViewConfiguration;
@class NSEvent;

namespace eacp::Graphics::detail
{
WKWebView* wkWebViewOf(WebView* view);

void attachWKWebViewToParent(WKWebView* webView, void* parentHandle);
void applyNativeZoom(WKWebView* webView, double clamped, double& storedZoom);
double readNativeZoom(WKWebView* webView, double storedZoom);
WebView* findFocusedWebView();

// Ignored on iOS.
struct WebKitOptions
{
    bool acceptFirstMouse = false;
    bool defaultContextMenu = true;
};

// Returns a +1 (alloc'd) instance.
WKWebView* createWebView(WKWebViewConfiguration* config,
                         const WebKitOptions& options);

// macOS only; asserts on iOS.
void armFileDrag(WKWebView* webView, const Vector<std::string>& paths);
void setFileDragStartedCallback(WKWebView* webView, Callback callback);

// macOS only; asserts on iOS.
void armWindowDrag(WKWebView* webView);

// `action` is "minimize", "maximize" (a toggle) or "close". macOS only; asserts
// on iOS.
void performWindowControl(WKWebView* webView, const std::string& action);

// macOS only. Call reportKeyVerdict once per key event, in delivery order; the
// callback gets each event the page left unhandled.
using UnhandledNSKeyCallback = std::function<void(NSEvent* event, bool isDown)>;
void setUnhandledKeyCallback(WKWebView* webView, UnhandledNSKeyCallback callback);
void reportKeyVerdict(WKWebView* webView, bool isDown, bool consumed);
} // namespace eacp::Graphics::detail
