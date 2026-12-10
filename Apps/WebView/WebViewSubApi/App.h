#pragma once

#include "Types.h"
#include <eacp/WebView/WebView.h>

namespace WebViewSubApiDemo
{
using namespace eacp;

struct MyApp : Graphics::BridgedWebViewApp<Api::RootApi>
{
    MyApp()
        : BridgedWebViewApp(Graphics::embeddedOptions("SubApiApp"))
    {
    }
};
} // namespace WebViewSubApiDemo
