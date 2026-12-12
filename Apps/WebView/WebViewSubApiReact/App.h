#pragma once

#include "Types.h"
#include <eacp/WebView/WebView.h>

namespace WebViewSubApiReactDemo
{
using namespace eacp;

struct MyApp
{
    MyApp()
    {
        Graphics::setApplicationMenuBar(Graphics::buildDefaultWebViewMenuBar(),
                                        window);
    }

    Api::RootApi root;
    Graphics::WebView webView {Graphics::embeddedOptions("SubApiReactApp")};
    Graphics::WebViewBridge transport {webView, root};
    Graphics::Window window {webView};
};
} // namespace WebViewSubApiReactDemo
