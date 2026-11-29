#include "Common.h"

#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Graphics/Graphics.h>

#include <xcb/xcb.h>

#if EACP_HAS_XTEST
#include <xcb/xtest.h>
#endif

#include <csignal>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <optional>
#include <string>
#include <sys/types.h>
#include <unistd.h>
#include <vector>

// The WebKitGTK backend with a real X server under it: the helper process
// that runs WebKitGTK, its GtkPlug embedded in the WebView's window over
// XEmbed, what happens when it dies, the keys the page leaves unhandled, and
// a page laid out in the window's points whatever its scale. Its own binary,
// with a main that is not headless, run under Xvfb (Scripts/with-xvfb); with
// no X server every case skips, which EACP_REQUIRE_DISPLAY=1 turns into a
// failure.

using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

namespace WebViewGtkTests
{
constexpr auto windowTitle = "eacp WebView GTK tests";
constexpr auto helperComm = "eacp-webkit-hel";
constexpr auto settleTimeout = Time::MS {5000};
constexpr auto f2Evdev = 60;
constexpr auto aEvdev = 30;

bool cannotRun()
{
    if (!Apps::getAppEnvironment().headless && !getEnvValue("DISPLAY").empty())
        return false;

    check(getEnvValue("EACP_REQUIRE_DISPLAY") != "1",
          "EACP_REQUIRE_DISPLAY=1 but no X server was reachable");
    return true;
}

// The eacp-webkit-helper processes this one started, from /proc: what a
// crash test kills and what a teardown test waits to see gone.
std::vector<pid_t> helperProcesses()
{
    auto found = std::vector<pid_t> {};
    auto* directory = ::opendir("/proc");

    if (directory == nullptr)
        return found;

    while (auto* entry = ::readdir(directory))
    {
        auto pid = std::atoi(entry->d_name);

        if (pid <= 0)
            continue;

        auto stat = std::ifstream {"/proc/" + std::to_string(pid) + "/stat"};
        auto line = std::string {};
        std::getline(stat, line);

        auto open = line.find('(');
        auto close = line.rfind(')');

        if (open == std::string::npos || close == std::string::npos)
            continue;

        auto comm = line.substr(open + 1, close - open - 1);
        auto rest = line.substr(close + 2);

        if (comm != helperComm || rest.size() < 3)
            continue;

        auto state = rest[0];
        auto parent = std::atoi(rest.c_str() + 2);

        if (parent == ::getpid() && state != 'Z')
            found.push_back(pid);
    }

    ::closedir(directory);
    return found;
}

// A connection of the test's own, so what it asserts about windows comes from
// the server and not from the backend under test.
struct Probe
{
    Probe()
        : connection(xcb_connect(nullptr, nullptr))
    {
        if (xcb_connection_has_error(connection) != 0)
        {
            xcb_disconnect(connection);
            connection = nullptr;
            return;
        }

        root = xcb_setup_roots_iterator(xcb_get_setup(connection)).data->root;
    }

    ~Probe()
    {
        if (connection != nullptr)
            xcb_disconnect(connection);
    }

    std::vector<xcb_window_t> childrenOf(xcb_window_t window) const
    {
        auto children = std::vector<xcb_window_t> {};
        auto* reply = xcb_query_tree_reply(
            connection, xcb_query_tree(connection, window), nullptr);

        if (reply == nullptr)
            return children;

        auto* first = xcb_query_tree_children(reply);
        children.assign(first, first + xcb_query_tree_children_length(reply));
        std::free(reply);
        return children;
    }

    std::string nameOf(xcb_window_t window) const
    {
        auto* reply = xcb_get_property_reply(
            connection,
            xcb_get_property(
                connection, 0, window, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 0, 1024),
            nullptr);

        if (reply == nullptr)
            return {};

        auto name = std::string {(const char*) xcb_get_property_value(reply),
                                 (std::size_t) xcb_get_property_value_length(reply)};
        std::free(reply);
        return name;
    }

    std::optional<xcb_window_t> toplevelNamed(const std::string& name) const
    {
        for (auto window: childrenOf(root))
            if (nameOf(window) == name)
                return window;

        return std::nullopt;
    }

    // A window two levels under the toplevel: the NativeChildSurface's
    // container is one level down, and the helper's plug inside it the next.
    bool hasPlugIn(xcb_window_t toplevel) const
    {
        for (auto container: childrenOf(toplevel))
            if (!childrenOf(container).empty())
                return true;

        return false;
    }

    std::string resourceDatabase() const
    {
        auto* reply =
            xcb_get_property_reply(connection,
                                   xcb_get_property(connection,
                                                    0,
                                                    root,
                                                    XCB_ATOM_RESOURCE_MANAGER,
                                                    XCB_ATOM_STRING,
                                                    0,
                                                    65536),
                                   nullptr);

        if (reply == nullptr)
            return {};

        auto database =
            std::string {(const char*) xcb_get_property_value(reply),
                         (std::size_t) xcb_get_property_value_length(reply)};
        std::free(reply);
        return database;
    }

    void writeResourceDatabase(const std::string& database) const
    {
        xcb_change_property(connection,
                            XCB_PROP_MODE_REPLACE,
                            root,
                            XCB_ATOM_RESOURCE_MANAGER,
                            XCB_ATOM_STRING,
                            8,
                            (uint32_t) database.size(),
                            database.c_str());
        xcb_flush(connection);
    }

    bool canFakeInput() const
    {
#if EACP_HAS_XTEST
        const auto* extension = xcb_get_extension_data(connection, &xcb_test_id);
        return extension != nullptr && extension->present != 0;
#else
        return false;
#endif
    }

    void key(uint32_t evdevCode, bool pressed) const
    {
#if EACP_HAS_XTEST
        xcb_test_fake_input(connection,
                            pressed ? XCB_KEY_PRESS : XCB_KEY_RELEASE,
                            (uint8_t) (evdevCode + 8),
                            XCB_CURRENT_TIME,
                            root,
                            0,
                            0,
                            0);
        xcb_flush(connection);
#else
        (void) evdevCode;
        (void) pressed;
#endif
    }

    void tap(uint32_t evdevCode) const
    {
        key(evdevCode, true);
        key(evdevCode, false);
    }

    xcb_connection_t* connection = nullptr;
    xcb_window_t root = XCB_NONE;
};

WindowOptions windowSized(int width, int height)
{
    auto options = WindowOptions {};
    options.title = windowTitle;
    options.width = width;
    options.height = height;
    return options;
}

const std::string readyPage = R"HTML(<!doctype html><html><head><style>
  html,body{margin:0;height:100%;background:#2060c0}
</style></head><body><input id="field"><script>
  window.webkit.messageHandlers.ready.postMessage('ready');
</script></body></html>)HTML";

struct ShownPage
{
    explicit ShownPage(WebView::Options options = {},
                       int widthToUse = 320,
                       int heightToUse = 240)
        : width(widthToUse)
        , height(heightToUse)
        , webView(std::make_unique<WebView>(options))
        , window(windowSized(width, height))
    {
        content.addSubview(*webView);
        webView->setBounds({0.f, 0.f, (float) width, (float) height});

        webView->addScriptMessageHandler(
            "ready", [this](const std::string&) { ready = true; });
        webView->onNavigationFailed = [this](const std::string& error)
        { failures.push_back(error); };
        webView->loadHTML(readyPage);

        window.setContentView(content);
        window.setVisible(true);

        check(Threads::runEventLoopUntil([this] { return ready; },
                                         firstNavigationTimeout),
              "the page never loaded");
    }

    std::string evaluate(const std::string& script)
    {
        auto answered = false;
        auto result = std::string {};

        webView->evaluateJavaScript(script,
                                    [&](const std::string& value, const std::string&)
                                    {
                                        result = value;
                                        answered = true;
                                    });

        Threads::runEventLoopUntil([&] { return answered; }, webViewResultTimeout);
        return result;
    }

    bool embedded(const Probe& probe)
    {
        return Threads::runEventLoopUntil(
            [&]
            {
                auto toplevel = probe.toplevelNamed(windowTitle);
                return toplevel.has_value() && probe.hasPlugIn(*toplevel);
            },
            settleTimeout);
    }

    std::string innerSize() { return evaluate("innerWidth + 'x' + innerHeight"); }

    std::string expectedSize() const
    {
        return std::to_string(width) + "x" + std::to_string(height);
    }

    int width = 0;
    int height = 0;
    View content;
    std::unique_ptr<WebView> webView;
    Window window;
    bool ready = false;
    std::vector<std::string> failures;
};

auto tHelperRunsApart = test("WebViewGtk/thePageRunsInAHelperProcess") = []
{
    if (cannotRun())
        return;

    auto page = ShownPage {};

    check(WebView::isRuntimeAvailable());
    check(helperProcesses().size() == 1, "no eacp-webkit-helper child is running");
};

auto tPageEmbeds = test("WebViewGtk/thePageIsEmbeddedInTheWindow") = []
{
    if (cannotRun())
        return;

    auto probe = Probe {};
    auto page = ShownPage {};

    check(page.embedded(probe), "the helper's plug never appeared in the window");

    auto laidOut = Threads::runEventLoopUntil(
        [&] { return page.innerSize() == page.expectedSize(); }, settleTimeout);

    check(laidOut,
          "the page is " + page.innerSize() + ", not " + page.expectedSize());
};

auto tPageFollowsResize = test("WebViewGtk/theEmbeddedPageFollowsTheWebView") = []
{
    if (cannotRun())
        return;

    auto probe = Probe {};
    auto page = ShownPage {};
    check(page.embedded(probe));

    page.width = 200;
    page.height = 150;
    page.webView->setBounds({0.f, 0.f, 200.f, 150.f});

    auto laidOut = Threads::runEventLoopUntil(
        [&] { return page.innerSize() == page.expectedSize(); }, settleTimeout);

    check(laidOut,
          "the page is " + page.innerSize() + ", not " + page.expectedSize());
};

auto tHelperCrash = test("WebViewGtk/aCrashedHelperFailsTheNavigation") = []
{
    if (cannotRun())
        return;

    auto page = ShownPage {};
    auto helpers = helperProcesses();
    check(helpers.size() == 1);

    if (helpers.size() != 1)
        return;

    ::kill(helpers.front(), SIGKILL);

    check(Threads::runEventLoopUntil([&] { return !page.failures.empty(); },
                                     settleTimeout),
          "onNavigationFailed did not fire for the dead helper");

    auto answered = false;
    auto error = std::string {};

    page.webView->evaluateJavaScript("1 + 1",
                                     [&](const std::string&, const std::string& e)
                                     {
                                         error = e;
                                         answered = true;
                                     });

    check(Threads::runEventLoopUntil([&] { return answered; }, settleTimeout),
          "a script sent after the crash was never answered");
    check(!error.empty(), "a script sent after the crash reported no error");

    check(Threads::runEventLoopUntil([] { return helperProcesses().empty(); },
                                     settleTimeout),
          "the dead helper was never reaped");
};

auto tHelperEnds = test("WebViewGtk/theHelperEndsWithTheWebView") = []
{
    if (cannotRun())
        return;

    auto page = ShownPage {};
    check(helperProcesses().size() == 1);

    page.content.removeSubview(*page.webView);
    page.webView.reset();

    check(Threads::runEventLoopUntil([] { return helperProcesses().empty(); },
                                     settleTimeout),
          "the helper outlived its WebView");
};

auto tUnhandledKeys = test("WebViewGtk/keysThePageLeavesComeBack") = []
{
    if (cannotRun())
        return;

    auto probe = Probe {};

    if (!probe.canFakeInput())
    {
        LOG("XTest is not available: the key case cannot run.");
        return;
    }

    auto options = WebView::Options {};
    options.forwardUnhandledKeys = true;

    auto page = ShownPage {options};
    check(page.embedded(probe));

    page.evaluate("window.addEventListener('keydown', function (e) {"
                  "  if (e.key === 'a') e.preventDefault(); });"
                  "document.getElementById('field').blur(); true");

    auto unhandled = std::vector<KeyEvent> {};
    page.webView->onUnhandledKeyEvent = [&](const KeyEvent& event)
    {
        unhandled.push_back(event);
        return true;
    };

    page.webView->focusContent();

    check(
        Threads::runEventLoopUntil(
            [&] { return WebView::focused() == page.webView.get(); }, settleTimeout),
        "the page never took the focus");
    check(Threads::runEventLoopUntil(
              [&] { return page.evaluate("document.hasFocus()") == "true"; },
              settleTimeout),
          "the page's document never had the focus");

    probe.tap(aEvdev);
    probe.tap(f2Evdev);

    auto sawF2 = [&]
    {
        for (auto& event: unhandled)
            if (event.keyCode == KeyCode::F2 && event.type == KeyEventType::Down)
                return true;

        return false;
    };

    check(Threads::runEventLoopUntil(sawF2, settleTimeout),
          "F2, which the page left alone, never came back");

    for (auto& event: unhandled)
        check(event.keyCode != KeyCode::A, "a key the page consumed came back");
};

// A helper that cannot start fails the view rather than leaving its calls
// unanswered.
auto tMissingHelper = test("WebViewGtk/aMissingHelperFailsTheView") = []
{
    if (cannotRun())
        return;

    ::setenv("EACP_WEBKIT_HELPER", "/nonexistent/eacp-webkit-helper", 1);
    auto webView = WebView {};
    ::unsetenv("EACP_WEBKIT_HELPER");

    auto answered = false;
    auto error = std::string {};

    Threads::runEventLoopFor(Time::MS {100});
    webView.evaluateJavaScript("1",
                               [&](const std::string&, const std::string& e)
                               {
                                   error = e;
                                   answered = true;
                               });

    check(Threads::runEventLoopUntil([&] { return answered; }, settleTimeout),
          "a script on a view with no helper was never answered");
    check(!error.empty());
    check(helperProcesses().empty());
};

// The page's own zoom rides on top of the scale correction the helper makes.
auto tZoom = test("WebViewGtk/zoomScalesTheEmbeddedPage") = []
{
    if (cannotRun())
        return;

    auto probe = Probe {};
    auto page = ShownPage {};
    check(page.embedded(probe));

    page.webView->setZoom(2.0);
    check(page.webView->getZoom() == 2.0);

    auto zoomed = Threads::runEventLoopUntil(
        [&] { return page.evaluate("innerWidth") == "160"; }, settleTimeout);
    check(zoomed, "at zoom 2 the page is " + page.innerSize());
};

WebView::Options servingPages()
{
    auto options = WebView::Options {};
    options.schemes["app"] = [](std::string_view url)
    {
        auto html = "<!doctype html><title>" + std::string {url} + "</title>";
        auto response = ResourceResponse {};
        response.mimeType = "text/html";
        response.data.assign(html.begin(), html.end());
        return std::optional {response};
    };
    return options;
}

auto tHistory = test("WebViewGtk/navigatesBackAndForward") = []
{
    if (cannotRun())
        return;

    auto page = ShownPage {servingPages()};
    auto finished = std::vector<std::string> {};
    page.webView->onNavigationFinished = [&](const std::string& url)
    { finished.push_back(url); };

    auto loadAndWait = [&](auto&& navigate, const std::string& expected)
    {
        finished.clear();
        navigate();

        return Threads::runEventLoopUntil(
            [&]
            {
                return !finished.empty() && finished.back() == expected
                       && page.webView->getURL() == expected;
            },
            settleTimeout);
    };

    check(loadAndWait([&] { page.webView->loadURL("app://local/one"); },
                      "app://local/one"));
    check(loadAndWait([&] { page.webView->loadURL("app://local/two"); },
                      "app://local/two"));
    check(page.webView->canGoBack());
    check(!page.webView->canGoForward());

    check(loadAndWait([&] { page.webView->goBack(); }, "app://local/one"),
          "goBack did not return to the first page");
    check(Threads::runEventLoopUntil([&] { return page.webView->canGoForward(); },
                                     settleTimeout));

    check(loadAndWait([&] { page.webView->goForward(); }, "app://local/two"),
          "goForward did not return to the second page");
    check(Threads::runEventLoopUntil(
        [&] { return page.webView->getTitle() == "app://local/two"; },
        settleTimeout));

    check(loadAndWait([&] { page.webView->reload(); }, "app://local/two"),
          "reload did not finish on the same page");
};

// Xft.dpi 144 is a scale of 1.5: the page is laid out in points, not pixels,
// both at the scale the helper started at and after the window's scale moves
// under it. Only where the resource database is the suite's own (with-xvfb).
auto tScale = test("WebViewGtk/thePageIsLaidOutInPointsAtAnyScale") = []
{
    if (cannotRun())
        return;

    if (getEnvValue("EACP_XVFB_OUTPUT").empty())
    {
        LOG("The resource database belongs to the desktop session: the scale "
            "case is skipped.");
        return;
    }

    auto probe = Probe {};
    auto original = probe.resourceDatabase();

    probe.writeResourceDatabase("Xft.dpi:\t144\n");
    Threads::runEventLoopUntil([] { return primaryDisplay().backingScale == 1.5f; },
                               settleTimeout);

    {
        auto page = ShownPage {};
        check(page.embedded(probe));

        auto laidOut = Threads::runEventLoopUntil(
            [&] { return page.innerSize() == page.expectedSize(); }, settleTimeout);
        check(laidOut,
              "at 1.5 the page is " + page.innerSize() + ", not "
                  + page.expectedSize());

        probe.writeResourceDatabase("Xft.dpi:\t96\n");

        auto followed = Threads::runEventLoopUntil(
            [&]
            {
                return primaryDisplay().backingScale == 1.f
                       && page.innerSize() == page.expectedSize();
            },
            settleTimeout);
        check(followed,
              "after the scale moved to 1 the page is " + page.innerSize() + ", not "
                  + page.expectedSize());
    }

    probe.writeResourceDatabase(original);
    Threads::runEventLoopFor(Time::MS {300});
};
} // namespace WebViewGtkTests

namespace
{
int webViewGtkArgCount = 0;
char** webViewGtkArgValues = nullptr;
int webViewGtkExitCode = 0;

void runWebViewGtkTests()
{
    webViewGtkExitCode = nano::run(webViewGtkArgCount, webViewGtkArgValues);
}
} // namespace

// Apps::run wraps it: runEventLoopUntil needs a bootstrapped loop.
int main(int argc, char* argv[])
{
    webViewGtkArgCount = argc;
    webViewGtkArgValues = argv;

    Apps::run(runWebViewGtkTests);

    return webViewGtkExitCode;
}
