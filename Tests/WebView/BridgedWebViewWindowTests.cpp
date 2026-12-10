#include "Common.h"

#include <optional>
#include <type_traits>
// BridgedWebViewWindow on a live WebView: the api it owns is the one the page
// reaches through window.eacp.invoke, and the window it owns shows the view.

using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

namespace BridgedWebViewWindowTests
{
struct ShoutApi
{
    void reflect(Miro::ApiReflector& r) { r.commands<&ShoutApi::shout>(); }

    Message shout(const Message& message)
    {
        ++calls;
        return Message {message.text + "!"};
    }

    int calls = 0;
};

const std::string shoutingPage = R"HTML(<!doctype html><html><body><script>
  window.eacp.invoke('shout', { text: 'hi' }).then(function (reply) {
    window.webkit.messageHandlers.reply.postMessage(reply.text);
  });
</script></body></html>)HTML";

static_assert(
    std::is_base_of_v<BridgedWebViewWindow<ShoutApi>, BridgedWebViewApp<ShoutApi>>);

auto tPageReachesTheApi = test("BridgedWebViewWindow/pageReachesTheApi") = []
{
    auto shell = BridgedWebViewWindow<ShoutApi> {};
    auto reply = std::optional<std::string> {};

    shell.webView.addScriptMessageHandler(
        "reply", [&](const std::string& message) { reply = message; });
    shell.webView.loadHTML(shoutingPage);

    check(Threads::runEventLoopUntil([&] { return reply.has_value(); },
                                     firstNavigationTimeout));
    check(reply == "hi!");
    check(shell.api.calls == 1);
};

auto tWindowShowsTheView = test("BridgedWebViewWindow/windowShowsTheView") = []
{
    auto shell = BridgedWebViewWindow<ShoutApi> {};

    check(shell.webView.getWindow() == &shell.window);
};
} // namespace BridgedWebViewWindowTests
