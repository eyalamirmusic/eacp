#include "KillContentProcess.h"

#include <eacp/WebView/WebView.h>

#include <Gallery/Demo.h>

namespace BrowserDemo
{
using namespace eacp;
using namespace Graphics;

// A minimal browser demonstrating the window chrome options:
//
//   ICON (Apps/WebView/CMakeLists.txt)  bakes Icon.icns / Icon.ico into
//       the bundle / executable when built standalone — Finder, Explorer,
//       the Dock and the taskbar all show it, at rest and while running,
//       with no runtime code
//   WindowOptions::altTabIcon           the blue icon everywhere, except
//       the Windows Alt-Tab switcher, which shows this orange override
//   WebView::Options::statusBar         off, so hovering a link shows no
//       URL overlay — the same behaviour as WKWebView
//
// Type a URL in the address bar and press return to navigate.
//
// Debug > Kill Content Process kills the process that runs the page, as the
// system does under memory pressure, and the page reloads.

struct BrowserView final : View
{
    BrowserView()
    {
        addressBar.onSubmit([this](const std::string& text)
                            { webView.loadURL(withScheme(text)); });

        webView.loadURL(homePage);
        addChildren({addressBar, webView});
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        addressBar.setBounds(bounds.removeFromTop(44.f).inset(8.f, 7.f));
        webView.setBounds(bounds);
    }

    static std::string withScheme(const std::string& url)
    {
        if (url.find("://") != std::string::npos)
            return url;

        return "https://" + url;
    }

    static WebView::Options getWebViewOptions()
    {
        auto options = WebView::Options();
        options.statusBar = false;
        return options;
    }

    static constexpr auto homePage = "https://www.wikipedia.org";

    TextInput addressBar {std::string(homePage)};
    WebView webView {getWebViewOptions()};
};

Image decodeIcon(const std::string& name)
{
    auto png = ResEmbed::get(name, "BrowserIcon");
    return Image::decode(png.data(), png.getSize());
}

WindowOptions windowOptions()
{
    return {.title = "EACP Browser",
            .width = 1100,
            .height = 760,
            .minWidth = 480,
            .minHeight = 320,
            .altTabIcon = [] { return decodeIcon("AltTabIcon.png"); }};
}

MenuBar buildBrowserMenuBar(WebView& webView)
{
    auto debug = Menu {"Debug"};
    debug.add(MenuItem::withAction("Kill Content Process",
                                   [&webView] { killContentProcess(webView); }));

    auto bar = MenuBar {};
    bar.add(standardApplicationMenu("Browser"));
    bar.add(std::move(debug));
    return bar;
}

struct BrowserWithDebugMenu
{
    BrowserWithDebugMenu()
    {
        setApplicationMenuBar(buildBrowserMenuBar(shown.view.webView), shown.window);
    }

    ViewWindow<BrowserView> shown {windowOptions()};
};
} // namespace BrowserDemo

EACP_DEMO(Browser)
{
    return Apps::run<BrowserWithDebugMenu>();
}
