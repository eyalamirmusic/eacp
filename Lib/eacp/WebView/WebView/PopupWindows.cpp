#include "PopupWindows.h"

#include <eacp/Core/Threads/EventLoop.h>

namespace eacp::Graphics
{
struct PopupWindows::Popup
{
    using CloseHandler = std::function<void(Popup&)>;

    Popup(OwningPointer<WebView> popup, WindowOptions options, CloseHandler onClose)
        : closeHandler(std::move(onClose))
        , webView(std::move(popup))
        , window(*webView, asPopupWindow(std::move(options)))
    {
        webView->onClose = [this] { requestClose(); };
    }

    WindowOptions asPopupWindow(WindowOptions options)
    {
        options.isPrimary = false;
        options.onQuit = [this] { requestClose(); };
        return options;
    }

    void requestClose()
    {
        if (std::exchange(closing, true))
            return;

        closeHandler(*this);
    }

    CloseHandler closeHandler;
    OwningPointer<WebView> webView;
    bool closing = false;
    Window window;
};

PopupWindows::PopupWindows(WebView& openerToUse, OptionsFactory optionsToUse)
    : opener(openerToUse)
    , optionsFactory(std::move(optionsToUse))
    , popups(std::make_shared<PopupList>())
{
    opener.onNewWindowRequested = [this](OwningPointer<WebView> popup, auto&&)
    {
        open(std::move(popup));
        return true;
    };
}

PopupWindows::~PopupWindows()
{
    opener.onNewWindowRequested = [](auto&&, auto&&) { return false; };
}

int PopupWindows::size() const
{
    return popups->size();
}

WebView& PopupWindows::getWebView(int index)
{
    return *(*popups)[index]->webView;
}

// The close arrives from inside the popup's own WebView or Window callback,
// so the popup is destroyed on a later turn of the loop, and only if this
// list still exists by then.
void PopupWindows::open(OwningPointer<WebView> popup)
{
    auto closeLater = [list = std::weak_ptr(popups)](Popup& closed)
    {
        Threads::callAsync(
            [list, popupToRemove = &closed]
            {
                if (auto alive = list.lock())
                    alive->removeItem(*popupToRemove);
            });
    };

    popups->createNew(std::move(popup), optionsFactory(), closeLater);
}
} // namespace eacp::Graphics
