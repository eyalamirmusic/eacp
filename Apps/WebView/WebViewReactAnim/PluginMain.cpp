#include "Types.h"

#include <eacp/WebView/WebView.h>

// The same app as Main.cpp, packaged as a runtime-loaded plugin: the host
// owns the event loop, so the window is created and destroyed through the
// exported entry points instead of Apps::run<MyApp>().
namespace
{
using namespace eacp;
using namespace Graphics;

struct PluginApp : BridgedWebViewWindow<WebViewReactAnimDemo::Api::Clock>
{
    PluginApp()
        : BridgedWebViewWindow(embeddedOptions("ReactAnimApp"))
    {
        window.setTitle("WebViewReactAnim (plugin)");
    }

    Threads::Timer timer {[this] { api.update(); }, 120};
};

OwningPointer<PluginApp> app;
} // namespace

EACP_PLUGIN_EXPORT void reactanim_open_window()
{
    app.create();
}

EACP_PLUGIN_EXPORT void reactanim_close_window()
{
    app.reset();
}
