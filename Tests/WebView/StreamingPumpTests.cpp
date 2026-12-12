#include "Common.h"
#include <algorithm>
#include <cstring>
// Drives the macOS streaming scheme handler end-to-end on a real WKWebView:
// a page loaded from a custom streaming scheme issues a ranged fetch() against
// a sibling URL on the same scheme, and posts the status / headers / body back
// over a script message handler. This exercises the actual chunked pump (the
// background read -> main-thread didReceiveData loop) and the 206 / Range
// header path, not just the pure resolveRangeHeader logic.

using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

namespace
{
struct StreamingFetchResult
{
    int status = 0;
    std::string contentRange;
    std::string acceptRanges;
    std::string body;

    MIRO_REFLECT(status, contentRange, acceptRanges, body)
};

// 26 bytes; a closed range pulls out a known slice.
const std::string streamData = "abcdefghijklmnopqrstuvwxyz";

// The page only announces itself on load; the fetch waits for the test to
// ask, so booting the engine and the round trip each get a budget of their own.
const std::string streamingPageHtml = R"HTML(<!doctype html><html><body><script>
window.runFetch = async function () {
  try {
    const r = await fetch('teststream://host/data', { headers: { Range: 'bytes=2-5' } });
    const body = await r.text();
    window.webkit.messageHandlers.result.postMessage(JSON.stringify({
      status: r.status,
      contentRange: r.headers.get('Content-Range'),
      acceptRanges: r.headers.get('Accept-Ranges'),
      body: body,
    }));
  } catch (e) {
    window.webkit.messageHandlers.result.postMessage(
        JSON.stringify({ error: String(e) }));
  }
};
window.webkit.messageHandlers.ready.postMessage('ready');
</script></body></html>)HTML";

StreamingProvider testProvider()
{
    return [](std::string_view url) -> std::optional<StreamingResource>
    {
        auto isData = Strings::contains(url, "/data");
        const auto* payload = isData ? &streamData : &streamingPageHtml;

        auto resource = StreamingResource {};
        resource.mimeType =
            isData ? "application/octet-stream" : "text/html; charset=utf-8";
        resource.size = payload->size();
        resource.read = [payload](RangeSize offset, ByteSpan out) -> int
        {
            if (offset >= payload->size())
                return 0;

            auto available = payload->size() - static_cast<std::size_t>(offset);
            auto count = std::min(static_cast<std::size_t>(out.size()), available);
            std::memcpy(out.data(), payload->data() + offset, count);
            return (int) count;
        };
        return resource;
    };
}
} // namespace

auto tStreamingRangeFetch = test("StreamingPump/rangeFetchReturns206Slice") = []
{
    auto options = WebView::Options {};
    options.streamingSchemes["teststream"] = testProvider();

    // This is the only suite in the binary that registers a custom scheme, and
    // WebView2 fails any later environment that shares a user-data folder with
    // one registering a different set (ERROR_INVALID_STATE). Without its own
    // folder this passes alone and fails whenever a plain WebView test ran
    // first — i.e. every time the whole binary is run in one process.
    options.userDataFolderSuffix = "streamingpump";

    auto webView = WebView {options};
    auto window = Window {};
    window.setContentView(webView);

    auto ready = false;
    webView.addScriptMessageHandler("ready",
                                    [&](const std::string&) { ready = true; });

    auto done = false;
    auto message = std::string {};
    webView.addScriptMessageHandler("result",
                                    [&](const std::string& m)
                                    {
                                        message = m;
                                        done = true;
                                    });

    webView.loadURL("teststream://host/index.html");

    auto pageReady =
        Threads::runEventLoopUntil([&] { return ready; }, firstNavigationTimeout);
    check(pageReady, "stage 1: environment and first navigation");

    if (!pageReady)
        return;

    webView.evaluateJavaScript("window.runFetch()");

    auto fetchDone =
        Threads::runEventLoopUntil([&] { return done; }, webViewResultTimeout);
    check(fetchDone, "stage 2: ranged fetch round trip");

    auto result = Miro::createFromJSONString<StreamingFetchResult>(message);
    check(result.status == 206);
    check(result.body == "cdef");
    check(result.contentRange == "bytes 2-5/26");
    check(result.acceptRanges == "bytes");
};
