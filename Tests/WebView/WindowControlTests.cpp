#include "Common.h"
// window-controls.js (auto-injected) exposes window.__eacpResolveWindowButton,
// which classifies an element as a caption-button role (minimize / maximize /
// close). These assert that classification on a real engine, plus the
// attributes the shim mirrors onto <html> so pages can drive their chrome
// from pure CSS: data-eacp-platform and data-eacp-maximized.

using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

namespace
{
// One button per role, a glyph child inside one of them (the custom property
// inherits, so a click landing on the glyph still resolves), and an unmarked
// sibling. `ready` gates queries until document-start injection has run.
const std::string windowControlPageHtml = R"HTML(
<!doctype html>
<html>

<head>
<style>
  #min   { --eacp-window-button: minimize; }
  #max   { --eacp-window-button: maximize; }
  #close { --eacp-window-button: close; }
</style>
</head>

<body>
  <button id="min"></button>
  <button id="max"><span id="glyph">x</span></button>
  <button id="close"></button>
  <div id="outside">body</div>
  <script>window.webkit.messageHandlers.ready.postMessage('ready');</script>
</body>

</html>
)HTML";

struct WindowControlFixture
{
    WebView webView {};
    Window window {};

    WindowControlFixture()
    {
        window.setContentView(webView);
        loadUntilReady(webView, windowControlPageHtml);
    }

    std::string buttonOf(const std::string& selector)
    {
        return evaluate(webView,
                        "window.__eacpResolveWindowButton(document.querySelector('"
                            + selector + "'))");
    }
};
} // namespace

auto tRolesResolve = test("WindowControl/buttonRolesResolve") = []
{
    auto fix = WindowControlFixture {};
    check(fix.buttonOf("#min") == "minimize");
    check(fix.buttonOf("#max") == "maximize");
    check(fix.buttonOf("#close") == "close");
};

auto tGlyphChildResolves = test("WindowControl/childOfButtonResolves") = []
{
    auto fix = WindowControlFixture {};
    // Inherits -> a glyph inside the button is still a hit.
    check(fix.buttonOf("#glyph") == "maximize");
};

auto tUnmarkedIsEmpty = test("WindowControl/unmarkedElementIsEmpty") = []
{
    auto fix = WindowControlFixture {};
    check(fix.buttonOf("#outside").empty());
};

auto tPlatformAttribute = test("WindowControl/platformAttributeMirrorsNative") = []
{
    auto fix = WindowControlFixture {};
    auto attribute = evaluate(
        fix.webView, "document.documentElement.getAttribute('data-eacp-platform')");
    check(attribute
          == (Platform::isWindows() ? "windows"
              : Platform::isLinux() ? "linux"
                                    : "mac"));
};

auto tMaximizedAttribute = test("WindowControl/maximizedAttributeTracksNative") = []
{
    // Native reports maximize toggles through __eacpSetMaximized; the page
    // keys its restore glyph off the resulting <html> attribute.
    auto fix = WindowControlFixture {};

    auto hasAttribute = [&fix]
    {
        return evaluate(
            fix.webView,
            "document.documentElement.hasAttribute('data-eacp-maximized')"
            " ? 'yes' : 'no'");
    };

    check(hasAttribute() == "no");

    evaluate(fix.webView, "window.__eacpSetMaximized(true)");
    check(hasAttribute() == "yes");

    evaluate(fix.webView, "window.__eacpSetMaximized(false)");
    check(hasAttribute() == "no");
};
