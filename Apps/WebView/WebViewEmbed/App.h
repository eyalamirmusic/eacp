#pragma once

#include "Types.h"

#include <eacp/WebView/WebView.h>

namespace WebViewEmbedDemo
{
using namespace eacp;
using namespace Graphics;

struct MyApp : BridgedWebViewApp<Api::ParametersApi>
{
    MyApp()
        : BridgedWebViewApp(embeddedOptions("WebViewEmbedApp"))
    {
    }

    Threads::Timer timer {[this] { api.advanceTick(); }, 30};
};
} // namespace WebViewEmbedDemo
