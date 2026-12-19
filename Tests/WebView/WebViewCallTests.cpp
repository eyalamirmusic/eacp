#include "Common.h"
// Drives the C++ -> page call path on a real WKWebView: the page registers
// functions with window.eacp.expose(...), and the native side calls them via
// WebViewBridge::call(...), awaiting the resolved value. Covers a synchronous
// exposed function, an async (Promise-returning) one, the typed overload, and
// the error path — proving Miro/eacp can call async JavaScript from C++ and
// get the result back as an eacp Async.

using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

namespace
{
// Registers three exposed functions and signals readiness so the test
// only calls once window.eacp.expose has run. `echoAsync` returns a
// Promise that settles on a later tick — the case that plain
// evaluateJavaScript could never await.
std::string callPageHtml()
{
    return "<!doctype html><html><body>" + scriptTag("call-page.js")
           + "</body></html>";
}

// Builds a live WebView + bridge, loads the page, and pumps until the
// page has registered its exposed functions.
struct CallFixture
{
    WebView webView {};
    Window window {};
    WebViewBridge transport {webView};

    CallFixture()
    {
        window.setContentView(webView);
        loadUntilReady(webView, callPageHtml());
    }
};
} // namespace

auto tCallSyncExposedFunction =
    test("WebViewCall/callsSynchronousExposedFunction") = []
{
    auto fix = CallFixture {};

    auto result = fix.transport.call("echo", Miro::toJSON(Message {"hi"}))
                      .waitFor(webViewResultTimeout);

    check(result.isObject());
    check(result["text"].asString() == "hi!");
};

auto tCallAsyncExposedFunction = test("WebViewCall/awaitsAsyncExposedFunction") = []
{
    auto fix = CallFixture {};

    auto result = fix.transport.call("echoAsync", Miro::toJSON(Message {"hi"}))
                      .waitFor(webViewResultTimeout);

    check(result.isObject());
    check(result["text"].asString() == "hi-async");
};

auto tCallTypedOverload = test("WebViewCall/typedOverloadRoundTrips") = []
{
    auto fix = CallFixture {};

    auto reply = fix.transport.call<Message>("echo", Message {"yo"})
                     .waitFor(webViewResultTimeout);

    check(reply.text == "yo!");
};

auto tCallThrowingFunctionRejects =
    test("WebViewCall/exposedThrowSurfacesAsRejection") = []
{
    auto fix = CallFixture {};

    auto threw = false;
    try
    {
        fix.transport.call("boom").waitFor(webViewResultTimeout);
    }
    catch (const Threads::AsyncError& e)
    {
        threw = true;
        check(Strings::contains(e.what(), "kaboom"));
    }

    check(threw);
};

auto tCallMissingFunctionRejects =
    test("WebViewCall/missingFunctionSurfacesAsRejection") = []
{
    auto fix = CallFixture {};

    auto threw = false;
    try
    {
        fix.transport.call("nope").waitFor(webViewResultTimeout);
    }
    catch (const Threads::AsyncError& e)
    {
        threw = true;
        check(Strings::contains(e.what(), "no exposed function"));
    }

    check(threw);
};
