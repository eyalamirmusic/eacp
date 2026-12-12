#pragma once

#include "Types.h"
#include <eacp/WebView/WebView.h>

namespace WebViewTodoDemo
{
using namespace eacp;

struct MyApp
{
    MyApp()
    {
        Graphics::setApplicationMenuBar(Graphics::buildDefaultWebViewMenuBar(),
                                        window);
    }

    Api::TodosApi todos;
    Graphics::WebView webView {Graphics::embeddedOptions("TodoApp")};
    Graphics::WebViewBridge transport {webView, todos};
    Graphics::Window window {webView};
};
} // namespace WebViewTodoDemo
