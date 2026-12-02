#include "BubbleCanvas.h"
#include "LayoutTiming.h"

#include <eacp/Core/Utils/Strings.h>
#include <eacp/WebView/WebView.h>

#include <cstdio>

using namespace eacp;
using namespace NativeChatViews;

namespace
{
Graphics::Rect parseRect(const Vector<std::string>& fields, int first)
{
    return {Strings::parseFloatOr(fields[first]),
            Strings::parseFloatOr(fields[first + 1]),
            Strings::parseFloatOr(fields[first + 2]),
            Strings::parseFloatOr(fields[first + 3])};
}

// The page is web/, embedded as-is by res_embed_add under ChatPage and served
// on the embedded scheme, so index.html loads chat.css and the scripts by
// relative URL. It is loaded by hand once the layout handler is registered.
Graphics::WebView::Options webOptions()
{
    auto options = Graphics::embeddedOptions("ChatPage");
    options.embedded.preferDevServer = false;
    options.embedded.autoLoad = false;
    return options;
}

// EACP_CHAT_SCROLL=native leaves scrolling to WebKit; anything else, and the
// default, has the page scroll the list itself from its wheel handler.
std::string scrollMode()
{
    return getEnvValue("EACP_CHAT_SCROLL") == "native" ? "native" : "js";
}

std::string pageURL(const Graphics::WebView::Options& options)
{
    auto& embedded = options.embedded;
    return embedded.scheme + "://" + embedded.host + "/" + embedded.indexFile
           + "?scroll=" + scrollMode();
}

// The page fills the window and the GPU canvases are native siblings above
// it. Each "layout" message carries the list's visible rect, every slot's
// rect, in page coordinates, and the time the page made it, as
// "x y w h;id x y w h;...;@ms".
struct ChatRoot final : Graphics::View
{
    ChatRoot()
    {
        addSubview(webView);

        webView.addScriptMessageHandler(
            "layout", [this](const std::string& body) { applyLayout(body); });
        webView.loadURL(pageURL(webOptions()));
        std::printf("NativeChatViews: scroll mode %s\n", scrollMode().c_str());
    }

    void resized() override { webView.setBounds(getLocalBounds()); }

    BubbleCanvas& canvasAt(int index)
    {
        while (canvases.size() <= index)
        {
            auto& canvas = canvases.createNew();
            canvas.onWheel = [this](Graphics::Point delta) { scrollPage(delta); };
            addSubview(canvas);
        }

        return *canvases[index];
    }

    Graphics::Rect toRoot(const Graphics::Rect& pageRect) const
    {
        auto origin = webView.getBounds();
        return pageRect.withPosition(pageRect.x + origin.x, pageRect.y + origin.y);
    }

    void applyLayout(const std::string& body)
    {
        auto records = Strings::split(body, ';');

        if (records.empty())
            return;

        auto clipFields = Strings::split(records[0], ' ');

        if (clipFields.size() != 4)
            return;

        auto clip = toRoot(parseRect(clipFields, 0)).intersection(getLocalBounds());

        auto sentMs = 0.0;

        for (auto index = 1; index < records.size(); ++index)
        {
            if (records[index].starts_with('@'))
            {
                sentMs = Strings::parseOr(records[index].substr(1), 0.0);
                continue;
            }

            auto fields = Strings::split(records[index], ' ');

            if (fields.size() != 5)
                continue;

            auto id = Strings::parseIntOr(fields[0], -1);

            if (id >= 0)
                canvasAt(id).place(toRoot(parseRect(fields, 1)), clip);
        }

        ++layoutMessages;

        if (timingEnabled && sentMs > 0.0)
            timing.record(sentMs);
    }

    void scrollPage(Graphics::Point delta)
    {
        webView.evaluateJavaScript("chatScrollBy(" + std::to_string(delta.x) + ","
                                   + std::to_string(delta.y) + ")");
    }

    Graphics::WebView webView {webOptions()};
    OwnedVector<BubbleCanvas> canvases;
    int layoutMessages = 0;
    bool timingEnabled = getEnvValue("EACP_CHAT_TIMING") == "1";
    LayoutTiming timing;
};

Graphics::WindowOptions windowOptions()
{
    auto options = Graphics::WindowOptions {};
    options.width = 520;
    options.height = 820;
    options.minWidth = 320;
    options.minHeight = 400;
    options.title = "Native views in a WebView chat";
    return options;
}

void stamp(Graphics::Image& onto,
           const Graphics::Image& image,
           const Graphics::Rect& at,
           float scale)
{
    auto left = static_cast<int>(at.x * scale);
    auto top = static_cast<int>(at.y * scale);

    for (auto y = 0; y < image.height(); ++y)
        for (auto x = 0; x < image.width(); ++x)
            onto.set(left + x, top + y, image.at(x, y));
}

// EACP_CHAT_SNAPSHOT=<file.png> scrolls the first slot half under the header,
// writes the window's content to the file and quits: a check of the layout
// that needs no screen recording permission. The canvases are stamped over the
// page here because View::renderToImageAsync draws web content last, over
// every sibling, which is not how the screen stacks them.
//
// EACP_CHAT_SYNTHETIC=<seconds> has the page scroll itself down and back for
// that long, then prints one timing summary over the whole run and quits.
struct NativeChatApp
{
    NativeChatApp()
    {
        if (!snapshotPath.empty())
            Threads::callAfter(Time::MS {3000}, [this] { scrollForSnapshot(); });

        if (syntheticSeconds > 0)
            Threads::callAfter(Time::MS {2500}, [this] { startSyntheticScroll(); });
    }

    void startSyntheticScroll()
    {
        root.timingEnabled = true;
        root.timing.periodic = false;
        root.timing.printSummary("discarded before the run");
        root.webView.evaluateJavaScript("chatSyntheticScroll("
                                        + std::to_string(syntheticSeconds) + ")");

        Threads::callAfter(Time::MS {syntheticSeconds * 1000 + 500},
                           [this]
                           {
                               auto label = "synthetic scroll, mode " + scrollMode();
                               root.timing.printSummary(label.c_str());
                               std::printf("layout messages in all: %d\n",
                                           root.layoutMessages);
                               Apps::quit();
                           });
    }

    void scrollForSnapshot()
    {
        root.webView.evaluateJavaScript("chatScrollToClipFirstSlot()");
        Threads::callAfter(Time::MS {1500}, [this] { writeSnapshot(); });
    }

    void writeSnapshot()
    {
        root.webView.renderToImageAsync(snapshotScale)
            .then([this](const Graphics::Image& page) { finishSnapshot(page); });
    }

    void finishSnapshot(const Graphics::Image& pageImage)
    {
        auto page = pageImage;

        for (auto& canvas: root.canvases)
        {
            auto bounds = canvas->getBounds();
            std::printf("canvas visible=%d at %.1f %.1f %.1f x %.1f\n",
                        canvas->isVisible() ? 1 : 0,
                        bounds.x,
                        bounds.y,
                        bounds.w,
                        bounds.h);

            if (canvas->isVisible())
                stamp(page,
                      canvas->renderToImage(snapshotScale),
                      bounds,
                      snapshotScale);
        }

        page.save(FilePath(snapshotPath));
        std::printf("NativeChatViews: %d layout messages, snapshot %s\n",
                    root.layoutMessages,
                    snapshotPath.c_str());
        Apps::quit();
    }

    static constexpr float snapshotScale = 2.f;

    std::string snapshotPath = getEnvValue("EACP_CHAT_SNAPSHOT");
    int syntheticSeconds = Strings::parseIntOr(getEnvValue("EACP_CHAT_SYNTHETIC"));
    ChatRoot root;
    Graphics::Window window {root, windowOptions()};
};
} // namespace

int main()
{
    return Apps::run<NativeChatApp>();
}
