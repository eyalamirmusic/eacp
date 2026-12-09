#pragma once

#include "Types.h"

#include <eacp/WebView/WebView.h>

namespace WebViewEmbedDemo
{
using namespace eacp;
using namespace Graphics;

struct MyApp
{
    MyApp()
    {
        transport.getBridge().use(params);

        setApplicationMenuBar(buildDefaultWebViewMenuBar(), window);
    }

    // params declared first → destructed last (after the transport's
    // bridge has torn down its listeners and handlers).
    Api::ParametersApi params;
    WebView webView {embeddedOptions("WebViewEmbedApp")};
    WebViewBridge transport {webView};
    Window window {webView};
    Threads::Timer timer {[this] { params.advanceTick(); }, 30};
};
} // namespace WebViewEmbedDemo
