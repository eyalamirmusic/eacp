#pragma once

#include "Types.h"
#include <eacp/WebView/WebView.h>

namespace WebViewTodoDemo
{
using namespace eacp;

struct MyApp : Graphics::BridgedWebViewApp<Api::TodosApi>
{
    MyApp()
        : BridgedWebViewApp(Graphics::embeddedOptions("TodoApp"))
    {
    }
};
} // namespace WebViewTodoDemo
