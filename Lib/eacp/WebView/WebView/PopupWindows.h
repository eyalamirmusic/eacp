#pragma once

#include "WebView.h"

#include <eacp/Graphics/Window/Window.h>

#include <memory>

namespace eacp::Graphics
{
// Gives every window.open / target="_blank" popup of `opener` a window of its
// own, and lets it go when the page calls window.close() or the user closes
// the window. Takes over opener.onNewWindowRequested, so declare it after the
// WebView it serves.
//
// Each popup's window is built from `options()`, with isPrimary and onQuit
// replaced: a popup's window never ends the app, and closing it closes the
// popup.
class PopupWindows
{
public:
    using OptionsFactory = std::function<WindowOptions()>;

    explicit PopupWindows(
        WebView& openerToUse,
        OptionsFactory optionsToUse = [] { return WindowOptions {}; });
    ~PopupWindows();

    PopupWindows(const PopupWindows&) = delete;
    PopupWindows& operator=(const PopupWindows&) = delete;

    int size() const;
    WebView& getWebView(int index);

private:
    struct Popup;
    using PopupList = OwnedVector<Popup>;

    void open(OwningPointer<WebView> popup);

    WebView& opener;
    OptionsFactory optionsFactory;
    std::shared_ptr<PopupList> popups;
};
} // namespace eacp::Graphics
