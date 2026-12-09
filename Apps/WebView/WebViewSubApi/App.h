#pragma once

#include "Types.h"
#include <eacp/WebView/WebView.h>

namespace WebViewSubApiDemo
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
    Graphics::WebView webView {Graphics::embeddedOptions("SubApiApp")};
    Graphics::WebViewBridge transport {webView, root};
    Graphics::Window window {webView};
};
} // namespace WebViewSubApiDemo
