#include <eacp/WebView/WebView.h>

#include <Gallery/Demo.h>

namespace SimpleViewDemo
{
using namespace eacp;
using namespace Graphics;

struct ParentView final : View
{
    ParentView()
    {
        webView.loadURL(
            "https://developer.mozilla.org/en-US/docs/Web/API/Window/open");
        addChildren({webView});
    }

    void resized() override { scaleToFit({webView}); }

    WebView webView;
    PopupWindows popups {webView};
};
} // namespace SimpleViewDemo

EACP_DEMO(SimpleView)
{
    return Graphics::runWindowedApp<ParentView>();
}
