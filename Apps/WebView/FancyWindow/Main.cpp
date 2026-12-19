#include <eacp/WebView/WebView.h>

#include <Gallery/Demo.h>
#include <Gallery/WebPage.h>

namespace FancyWindowDemo
{
using namespace eacp;
using namespace Graphics;

// Resources/page.html demonstrates frameless-window chrome, all declared in
// CSS — no message handlers, no platform sniffing, no window-state JS:
//
//   --eacp-app-region: drag       the title bar moves the window
//   --eacp-window-button: ...     min / max / close caption buttons
//   [data-eacp-platform="..."]    which chrome to render (set by the library)
//   [data-eacp-maximized]         maximize vs restore glyph (kept in sync
//                                 by the library, so it can't drift)
//
// The WebView opts into acceptFirstMouse, so the drag works even when the
// window is in the background: the click that activates the window also
// reaches the page, instead of needing one click to focus and a second to
// drag. Switch to another app and drag this window's title bar to see it.
struct RootView final : View
{
    RootView() { addChildren({webView}); }

    void resized() override { scaleToFit({webView}); }

    // acceptFirstMouse lets the title-bar drag start from an unfocused
    // window in a single gesture (see the page comment above).
    static WebView::Options getWebViewOptions()
    {
        auto options = WebView::Options();
        options.acceptFirstMouse = true;
        return options;
    }

    WebView webView {getWebViewOptions()};
};

struct MyApp
{
    MyApp() { rootView.webView.loadHTML(Gallery::webPage("FancyWindowPage")); }

    // Mirrors the Electron window's titleBarStyle: 'hidden' + backgroundColor
    // + trafficLightPosition so the native window's chrome matches the web
    // app. A FullSizeContentView with a transparent, separator-less titlebar
    // lets the web app's own header render under the traffic lights as one
    // seamless black bar.
    //
    // Windows has no chrome to integrate with, so there the demo is a
    // frameless rounded window whose web title bar IS the chrome: drag
    // region, demo button, and the caption buttons. Resizable keeps the
    // invisible frame's edge band live, so the window still resizes.
    static WindowOptions getOptions()
    {
        auto options = WindowOptions {
            .width = 800, .height = 540, .minWidth = 640, .minHeight = 420};

        if (Platform::isWindows())
        {
            options.flags = {WindowFlags::Borderless, WindowFlags::Resizable};
            options.cornerRadius = 12.f;
            return options;
        }

        options.flags.emplace_back(WindowFlags::FullSizeContentView);
        options.showTitle = false;

        options.titlebarTransparent = true;
        options.showTitlebarSeparator = false;
        // Centers the ~54x16pt button cluster in the 88px-wide, 52px-tall
        // corner the web title bar reserves for it (padding-left: 88).
        options.trafficLightPosition = Point {17.f, 18.f};
        options.backgroundColor = Color::black();

        return options;
    }

    RootView rootView;
    Window window {rootView, getOptions()};
};
} // namespace FancyWindowDemo

EACP_DEMO(FancyWindow)
{
    return eacp::Apps::run<MyApp>();
}
