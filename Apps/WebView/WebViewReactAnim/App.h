#pragma once

#include "Types.h"

#include <eacp/WebView/WebView.h>

namespace WebViewReactAnimDemo
{
using namespace eacp;
using namespace Graphics;

struct MyApp
{
    MyApp() { setApplicationMenuBar(buildDefaultWebViewMenuBar(), window); }

    // Declaration order matters: clock comes first so it's destructed
    // *last*, after the transport's bound listeners have torn down.
    // (EA::Broadcaster's destructor also nulls listener back-pointers
    // as a defence-in-depth, but the right ordering is the contract.)
    Api::Clock clock;
    WebView webView {embeddedOptions("ReactAnimApp")};
    WebViewBridge transport {webView, clock};
    Window window {webView};
    Threads::Timer timer {[&] { clock.update(); }, 120};
};
} // namespace WebViewReactAnimDemo
