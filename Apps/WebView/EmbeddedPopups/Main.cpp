#include <eacp/WebView/WebView.h>
#include <EmbeddedPopupsResources.h>

#include <Gallery/Demo.h>

namespace EmbeddedPopupsDemo
{
using namespace eacp;
using namespace Graphics;

WindowOptions childWindowOptions()
{
    auto opts = WindowOptions {};
    opts.title = "Child window";
    opts.width = 420;
    opts.height = 320;
    return opts;
}

struct ParentView final : View
{
    ParentView() { addChildren({webView}); }

    void resized() override { scaleToFit({webView}); }

    WebView webView {embeddedOptions("EmbeddedPopupsApp")};
    PopupWindows popups {webView, childWindowOptions};
};
} // namespace EmbeddedPopupsDemo

EACP_DEMO(EmbeddedPopups)
{
    return Graphics::runWindowedApp<ParentView>();
}
