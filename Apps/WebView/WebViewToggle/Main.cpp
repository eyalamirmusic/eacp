#include "App.h"

#include <Gallery/Demo.h>

namespace WebViewToggleDemo
{
// Auto-quit is armed here rather than in MyApp, which the app's tests build
// without the gallery.
struct ToggleDemoApp
{
    ToggleDemoApp() { Gallery::armAutoQuit(); }

    MyApp app;
};
} // namespace WebViewToggleDemo

EACP_DEMO(WebViewToggle)
{
    return eacp::Apps::run<ToggleDemoApp>(argc, argv);
}
