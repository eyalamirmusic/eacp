#pragma once

#include "Bridge.h"
#include "MenuHelpers.h"
#include "WebView.h"

#include <eacp/Graphics/Menu/Menu.h>
#include <eacp/Graphics/Window/Window.h>

namespace eacp::Graphics
{
// The shell of a WebView app: an Api bound to the page through a WebViewBridge,
// with the WebView shown in a window. The members are declared in their
// destruction contract's reverse: the api first, so it is destroyed last,
// after the bridge has torn down the handlers and listeners that hold it.
//
// Derive from it to add members of your own (a timer driving the api, say);
// they are destroyed before any of these.
template <typename Api>
struct BridgedWebViewWindow
{
    explicit BridgedWebViewWindow(WebView::Options options = {})
        : webView(std::move(options))
    {
    }

    Api api;
    WebView webView;
    WebViewBridge transport {webView, api};
    Window window {webView};
};

// A BridgedWebViewWindow as the application's own window, under the default
// WebView menu bar. A plugin, whose host owns the menu bar, uses
// BridgedWebViewWindow.
template <typename Api>
struct BridgedWebViewApp : BridgedWebViewWindow<Api>
{
    explicit BridgedWebViewApp(WebView::Options options = {})
        : BridgedWebViewWindow<Api>(std::move(options))
    {
        setApplicationMenuBar(buildDefaultWebViewMenuBar(), this->window);
    }
};
} // namespace eacp::Graphics
