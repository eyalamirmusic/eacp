#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/Graphics/Graphics.h>
#include <eacp/Graphics/View/View-Linux.h>

// A window on a page canvas that already has its layout when the window takes
// it, as a page sizing its canvas with CSS has: the window takes the canvas's
// size as it is built, so no resize follows. The presenting view is added to
// the content after the window is built, and laid out by the content's
// resized(), as an app building its tree in its constructor does; it must
// still be laid out and get a canvas of its own. Under node there is no page,
// and the window is headless. Exits 0 when every check held.

using namespace eacp;
using namespace eacp::Graphics;

extern "C"
{
    int eacp_test_page_canvas_make();
    int eacp_test_page_canvas_css_size(const char* selector, int height);
}

namespace
{
struct FillingView : View
{
    void resized() override
    {
        for (auto* child: getSubviews())
            child->setBounds(getLocalBounds());
    }
};

WindowOptions pageCanvasOptions()
{
    return {.title = "WebPageCanvasHarness", .width = 400, .height = 300};
}
} // namespace

struct WebPageCanvasHarness
{
    WebPageCanvasHarness()
    {
        if (!hasPage)
        {
            Console::print("no document: the window is headless");
            scope.call([this] { finish(nullptr); });
            return;
        }

        content.addSubview(presenter);
        requestViewSurface(presenter).onAvailable = [this] { surfaceAvailable(); };

        scope.callAfter(Time::MS {5000},
                        [this] { finish("the presenting view got no canvas"); });
    }

    void check(bool condition, const char* what)
    {
        Console::print(Strings::concat(condition ? "ok   " : "FAIL ", what));

        if (!condition)
            ++failures;
    }

    void surfaceAvailable()
    {
        auto* windowCanvas = static_cast<const char*>(window.getHandle());
        auto* surface = requestViewSurface(presenter).handle.surface;
        auto canvas = surface != nullptr
                          ? std::string(static_cast<const char*>(surface))
                          : std::string();

        check(windowCanvas != nullptr && std::string(windowCanvas) == "#page-canvas",
              "the window takes the page's canvas");
        check(window.getSize().x == 480.f && window.getSize().y == 360.f,
              "the window keeps the canvas's layout size");
        check(presenter.getBounds().w == 480.f && presenter.getBounds().h == 360.f,
              "a view added after the window was built is laid out");
        check(!canvas.empty()
                  && eacp_test_page_canvas_css_size(canvas.c_str(), 0) == 480
                  && eacp_test_page_canvas_css_size(canvas.c_str(), 1) == 360,
              "it gets a canvas of its own at its size");

        finish(nullptr);
    }

    void finish(const char* reason)
    {
        if (finished)
            return;

        finished = true;

        if (reason != nullptr)
            check(false, reason);

        Console::print(failures == 0 ? "PASS" : "FAIL");
        Apps::quit(failures == 0 ? 0 : 1);
    }

    bool hasPage = eacp_test_page_canvas_make() != 0;
    FillingView content;
    View presenter;
    Window window {content, pageCanvasOptions()};

    int failures = 0;
    bool finished = false;
    Threads::AsyncScope scope;
};

int main()
{
    return Apps::run<WebPageCanvasHarness>();
}
