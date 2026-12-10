#pragma once

#include "Types.h"
#include <eacp/WebView/WebView.h>

namespace WebViewSubApiReactDemo
{
using namespace eacp;

struct MyApp : Graphics::BridgedWebViewApp<Api::RootApi>
{
    MyApp()
        : BridgedWebViewApp(Graphics::embeddedOptions("SubApiReactApp"))
    {
    }
};
} // namespace WebViewSubApiReactDemo
