#include <eacp/WebView/WebView.h>

#include <Gallery/Demo.h>
#include <Gallery/WebPage.h>

namespace WebViewCameraDemo
{
using namespace eacp;
using namespace Graphics;

struct MyApp
{
    MyApp()
    {
        setApplicationMenuBar(buildDefaultWebViewMenuBar(), window);
        webView.loadHTML(Gallery::webPage("WebViewCameraPage"),
                         "https://localhost/");
    }

    WebView webView;
    Window window {webView};
};
} // namespace WebViewCameraDemo

EACP_DEMO(WebViewCamera)
{
    return eacp::Apps::run<MyApp>();
}
