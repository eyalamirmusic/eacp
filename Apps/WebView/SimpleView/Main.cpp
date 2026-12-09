#include <eacp/WebView/WebView.h>

#include <Gallery/Demo.h>

namespace SimpleViewDemo
{
using namespace eacp;
using namespace Graphics;

struct PopupWindow final
{
    PopupWindow(EA::OwningPointer<WebView> popup,
                std::function<void(PopupWindow*)> onClose)
        : closeHandler(std::move(onClose))
        , webView(std::move(popup))
        , window(*webView, makeWindowOptions())
    {
        webView->onClose = [this]() { requestClose(); };
    }

    std::function<void(PopupWindow*)> closeHandler;
    EA::OwningPointer<WebView> webView;
    bool closing = false;
    Window window;

private:
    WindowOptions makeWindowOptions()
    {
        auto opts = WindowOptions {};
        opts.isPrimary = false;
        opts.onQuit = [this]() { requestClose(); };
        return opts;
    }

    void requestClose()
    {
        if (closing)
            return;
        closing = true;
        if (closeHandler)
            closeHandler(this);
    }
};

struct ParentView final : View
{
    ParentView()
    {
        webView.loadURL(
            "https://developer.mozilla.org/en-US/docs/Web/API/Window/open");
        webView.onNewWindowRequested =
            [this](EA::OwningPointer<WebView> popup, const std::string&)
        {
            openPopup(std::move(popup));
            return true;
        };
        addChildren({webView});
    }

    void resized() override { scaleToFit({webView}); }

    void openPopup(EA::OwningPointer<WebView> popupWebView)
    {
        popups.createNew(std::move(popupWebView),
                         [this](PopupWindow* p)
                         { Threads::callAsync([this, p]() { closePopup(p); }); });
    }

    void closePopup(PopupWindow* popup) { popups.removeItem(*popup); }

    WebView webView;
    EA::OwnedVector<PopupWindow> popups;
};
} // namespace SimpleViewDemo

EACP_DEMO(SimpleView)
{
    return Graphics::runWindowedApp<ParentView>();
}
