#pragma once

#include "Types.h"

#include <eacp/WebView/WebView.h>

namespace WebViewReactAnimDemo
{
using namespace eacp;
using namespace Graphics;

struct MyApp : BridgedWebViewApp<Api::Clock>
{
    MyApp()
        : BridgedWebViewApp(embeddedOptions("ReactAnimApp"))
    {
    }

    Threads::Timer timer {[this] { api.update(); }, 120};
};
} // namespace WebViewReactAnimDemo
