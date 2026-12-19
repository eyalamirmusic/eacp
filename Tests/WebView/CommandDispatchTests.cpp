#include "Common.h"

#include <eacp/Core/Threads/Thread.h>

#include <cstdint>
#include <optional>
#include <type_traits>
// Drives the page -> C++ command path on a real WebView (window.eacp.invoke
// -> WebViewBridge::onMessage -> Miro dispatch). Covers the two features
// layered on top of the basic sync dispatch:
//
//   1. per-command execution mode — setCommandExecution(name, WorkerThread)
//      pushes a single command off the main thread while the rest stay on it
//   2. async Completer handlers — void(Req, Completer<Res>) that settle later
//      from a worker thread, resolving the page's invoke() Promise
//
// Both run end to end through the injected JS bridge shim, so they also
// exercise the wire round-trip, not just the C++ seam.

using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

namespace
{
void loadDispatchPage(WebView& webView)
{
    loadUntilReady(webView,
                   "<!doctype html><html><body>" + scriptTag("command-dispatch.js")
                       + scriptTag("ready.js") + "</body></html>");
}
} // namespace

// The platform web view is one ScriptHost among others, and the bridge still
// takes it by reference with nothing spelled out at the call site.
static_assert(std::is_base_of_v<ScriptHost, WebView>);
static_assert(std::is_constructible_v<WebViewBridge, WebView&>);

auto tPerCommandWorkerThread =
    test("CommandDispatch/perCommandMode/runsOnlyTaggedCommandOffMain") = []
{
    auto webView = WebView {};
    auto window = Window {};
    auto transport = WebViewBridge {webView};
    window.setContentView(webView);

    auto mainThread = Threads::currentThreadId();
    auto mainCmdThread = std::optional<std::uint64_t> {};
    auto workerCmdThread = std::optional<std::uint64_t> {};

    transport.getBridge().on<Message, Message>(
        "pingMain",
        std::function<Message(const Message&)> {[&](const Message& m)
                                                {
                                                    mainCmdThread =
                                                        Threads::currentThreadId();
                                                    return Message {m.text + "!"};
                                                }});

    transport.getBridge().on<Message, Message>(
        "pingWorker",
        std::function<Message(const Message&)> {[&](const Message& m)
                                                {
                                                    workerCmdThread =
                                                        Threads::currentThreadId();
                                                    return Message {m.text + "!"};
                                                }});

    transport.setCommandExecution("pingWorker", CommandExecution::WorkerThread);

    auto done = false;
    webView.addScriptMessageHandler("done",
                                    [&](const std::string&) { done = true; });

    loadDispatchPage(webView);
    webView.evaluateJavaScript("pingMainAndWorker()");

    check(Threads::runEventLoopUntil([&] { return done; }, firstNavigationTimeout));

    // The untagged command ran on the main loop; the tagged one ran on a
    // worker thread the bridge spawned just for it.
    check(mainCmdThread == mainThread);
    check(workerCmdThread != mainThread);
    check(workerCmdThread.has_value());
};

auto tAsyncCommandResolvesPageInvoke =
    test("CommandDispatch/asyncCommand/resolvesPageInvokeFromWorker") = []
{
    auto webView = WebView {};
    auto window = Window {};
    auto transport = WebViewBridge {webView};
    window.setContentView(webView);

    transport.getBridge().onAsync<Message, Message>(
        "slow",
        std::function<void(const Message&, Miro::Completer<Message>)> {
            [](const Message& m, Miro::Completer<Message> complete)
            {
                Threads::launch([m, complete]
                                { complete.resolve(Message {m.text + "-done"}); });
            }});

    auto result = std::string {};
    auto done = false;
    webView.addScriptMessageHandler("result",
                                    [&](const std::string& body)
                                    {
                                        result = body;
                                        done = true;
                                    });

    loadDispatchPage(webView);
    webView.evaluateJavaScript("invokeSlow()");

    check(Threads::runEventLoopUntil([&] { return done; }, firstNavigationTimeout));
    check(result == "go-done");
};

auto tAsyncCommandRejectsPageInvoke =
    test("CommandDispatch/asyncCommand/rejectSurfacesAsPageRejection") = []
{
    auto webView = WebView {};
    auto window = Window {};
    auto transport = WebViewBridge {webView};
    window.setContentView(webView);

    transport.getBridge().onAsync<Message, Message>(
        "fail",
        std::function<void(const Message&, Miro::Completer<Message>)> {
            [](const Message&, Miro::Completer<Message> complete)
            { Threads::launch([complete] { complete.reject("nope"); }); }});

    auto error = std::string {};
    auto done = false;
    webView.addScriptMessageHandler("error",
                                    [&](const std::string& body)
                                    {
                                        error = body;
                                        done = true;
                                    });

    loadDispatchPage(webView);
    webView.evaluateJavaScript("invokeFailing()");

    check(Threads::runEventLoopUntil([&] { return done; }, firstNavigationTimeout));
    check(error == "nope");
};
