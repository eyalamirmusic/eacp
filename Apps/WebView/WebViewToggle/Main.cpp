#include "App.h"

#include <Gallery/Demo.h>
#include <Gallery/DemoButton.h>

namespace WebViewToggleDemo
{
Gallery::DemoButtonColors toggleButtonColors()
{
    auto colors = Gallery::DemoButtonColors {};
    colors.normal = {0.33f, 0.56f, 0.90f, 1.0f};
    colors.hovered = {0.40f, 0.66f, 0.98f, 1.0f};
    colors.pressed = {0.24f, 0.42f, 0.70f, 1.0f};
    colors.text = {1.0f, 1.0f, 1.0f, 0.95f};
    return colors;
}

// A push button drawn by the framework itself, so the window's chrome stays
// fully native while the web content comes and goes. It lives here rather
// than in MyApp, which the app's tests build without the gallery.
struct ToggleDemoApp
{
    ToggleDemoApp()
    {
        auto& root = app.root;

        button.setText("Open WebView");
        button.setColors(toggleButtonColors());
        button.setBounds(root.buttonArea());
        button.onClick = [&root] { root.toggle(); };
        root.addSubview(button);

        root.onOpenChanged = [this](bool open)
        { button.setText(open ? "Close WebView" : "Open WebView"); };
    }

    MyApp app;
    Gallery::DemoButton button;
};
} // namespace WebViewToggleDemo

EACP_DEMO(WebViewToggle)
{
    return eacp::Apps::run<ToggleDemoApp>(argc, argv);
}
