#pragma once

#include <eacp/Core/App/Shutdown.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/WebView/WebView.h>
#include <NanoTest/NanoTest.h>
#include <ResEmbed/ResEmbed.h>

#include <memory>
#include <string>

struct Message
{
    std::string text;

    MIRO_REFLECT(text)
};

// Booting the engine and running document-start injection is by far the
// slowest step in these suites, and a contended CI runner has overshot 10s.
//
// The budget also has to cover a failed first launch *and* its retry, not just
// a slow one. When the WebView2 browser process dies during creation on a CI
// runner, the abort surfaces ~36s in, and the backend answers it by relaunching
// against a fresh environment (shouldRetryWebView2Create in WebView-Windows.cpp).
// At 30s the wait expired before that relaunch could finish, so the retry could
// never actually rescue the test. A healthy first navigation still costs ~8s,
// and the wait returns as soon as it settles, so the larger ceiling is only
// ever spent on a launch that already went wrong.
constexpr auto firstNavigationTimeout = eacp::Time::MS {90000};

// A round trip through an already-live page.
constexpr auto webViewResultTimeout = eacp::Time::MS {10000};

// Loads a page that posts a `ready` message once it is up, and waits for it.
// The message comes after document-start injection, so a test can query the
// page as soon as this returns.
inline void loadUntilReady(eacp::Graphics::WebView& webView, const std::string& html)
{
    auto ready = std::make_shared<bool>(false);

    webView.addScriptMessageHandler("ready",
                                    [ready](const std::string&) { *ready = true; });
    webView.loadHTML(html);

    nano::check(eacp::Threads::runEventLoopUntil([ready] { return *ready; },
                                                 firstNavigationTimeout),
                "the page never posted ready");
}

// One Fixture for the whole test process, built by the first caller and
// destroyed at app shutdown. Each case must still load its own page into it.
template <typename Fixture>
Fixture& sharedFixture()
{
    static auto& fixture = eacp::Apps::createAppScoped<Fixture>();
    return fixture;
}

// Runs a script in the live page and waits for its result, as a string.
inline std::string evaluate(eacp::Graphics::WebView& webView,
                            const std::string& script)
{
    return webView.callJS(script).waitFor(webViewResultTimeout);
}

// A file from Tests/WebView/Scripts.
inline std::string testScript(const std::string& name)
{
    return ResEmbed::get(name, "WebViewTests").toString();
}

inline std::string scriptTag(const std::string& name)
{
    return "<script>" + testScript(name) + "</script>";
}
