#include "Common.h"

#include <optional>
// PopupWindows on a live WebView: a window.open popup gets a window of its
// own built from the options factory, is released once it closes, and a
// close that lands after the PopupWindows is gone is dropped. Drives
// about:blank, so nothing touches the network.

using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

namespace PopupWindowsTests
{
const std::string openerPage = R"HTML(<!doctype html><html><body><script>
  window.openPopup = function () { window.open('about:blank', '_blank'); };
  window.webkit.messageHandlers.ready.postMessage('ready');
</script></body></html>)HTML";

struct PopupFixture
{
    PopupFixture()
    {
        opener.addScriptMessageHandler("ready",
                                       [this](const std::string&) { ready = true; });
        opener.loadHTML(openerPage);
        check(Threads::runEventLoopUntil([this] { return ready; },
                                         firstNavigationTimeout));
    }

    WindowOptions countedOptions()
    {
        ++optionsRequested;
        return {};
    }

    void openPopup()
    {
        opener.evaluateJavaScript("window.openPopup()");
        check(Threads::runEventLoopUntil([this] { return popups->size() == 1; },
                                         webViewResultTimeout));
    }

    WebView opener;
    Window window {opener};
    bool ready = false;
    int optionsRequested = 0;
    std::optional<PopupWindows> popups {
        std::in_place, opener, [this] { return countedOptions(); }};
};

auto tPopupGetsAWindow = test("PopupWindows/popupGetsAWindowOfItsOwn") = []
{
    auto fix = PopupFixture {};

    fix.openPopup();

    auto* popupWindow = fix.popups->getWebView(0).getWindow();
    check(popupWindow != nullptr);
    check(popupWindow != &fix.window);
    check(fix.optionsRequested == 1);
};

auto tClosedPopupIsReleased = test("PopupWindows/closedPopupIsReleased") = []
{
    auto fix = PopupFixture {};

    fix.openPopup();
    fix.popups->getWebView(0).onClose();

    check(Threads::runEventLoopUntil([&] { return fix.popups->size() == 0; },
                                     webViewResultTimeout));
};

auto tCloseAfterTheListIsGone =
    test("PopupWindows/closeAfterTheyAreGoneIsDropped") = []
{
    auto fix = PopupFixture {};

    fix.openPopup();
    fix.popups->getWebView(0).onClose();
    fix.popups.reset();

    check(Threads::flushMessageThread());
};

auto tOpenerDeclinesOnceTheyAreGone =
    test("PopupWindows/openerDeclinesPopupsOnceTheyAreGone") = []
{
    auto fix = PopupFixture {};

    fix.popups.reset();

    check(!fix.opener.onNewWindowRequested({}, "about:blank"));
};
} // namespace PopupWindowsTests
