#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/WebView/WebView.h>
#include <EmbeddedPopupsResources.h>

#include <Gallery/Demo.h>

namespace EmbeddedPopupsDemo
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
        return {.title = "Child window",
                .width = 420,
                .height = 320,
                .isPrimary = false,
                .onQuit = [this]() { requestClose(); }};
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
                         { scope.call([this, p] { closePopup(p); }); });
    }

    void closePopup(PopupWindow* popup) { popups.removeItem(*popup); }

    WebView webView {embeddedOptions("EmbeddedPopupsApp")};
    EA::OwnedVector<PopupWindow> popups;
    Threads::AsyncScope scope;
};
} // namespace EmbeddedPopupsDemo

EACP_DEMO(EmbeddedPopups)
{
    return Graphics::runWindowedApp<ParentView>();
}
