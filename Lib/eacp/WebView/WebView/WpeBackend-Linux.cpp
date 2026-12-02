#include "WebViewBackend-Linux.h"

#include "Engine/InProcessEngine-Linux.h"
#include "GLibPump-Linux.h"
#include "WebViewSurface-Linux.h"
#include "WpeFrame-Linux.h"
#include "WpePlatform-Linux.h"

#include <eacp/Graphics/View/View-Linux.h>
#include <eacp/Graphics/Window/LinuxWindowSurface-Linux.h>

#include <wpe/webkit.h>

#include <memory>
#include <utility>
#include <vector>

namespace eacp::Graphics::detail
{
namespace
{
constexpr auto freshFrameWait = Time::MS {100};

// WPE's surface: WebKit renders in process into frames this receives, and a
// child GPUView (WebViewSurface) puts the last one on screen.
class WpeSurface final : public LinuxWebSurface
{
public:
    WpeSurface(WebView& ownerToUse, WebKitWebView* webView, bool transparent)
        : owner(ownerToUse)
    {
        surfaceView = std::make_unique<WebViewSurface>(lastFrame);
        surfaceView->setTransparent(transparent);
        surfaceView->onPresented = [this] { host->bufferPresented(); };
        surfaceView->onBackingScaleChanged = [this](float) { pushGeometry(); };
        owner.addSubview(*surfaceView);

        host = std::make_unique<WpeViewHost>(webkit_web_view_get_wpe_view(webView));
        host->setFrameSink([this](const WpeFrameBytes& frame)
                           { frameRendered(frame); });
    }

    ~WpeSurface() override
    {
        surfaceView->onPresented = [] {};
        owner.removeSubview(*surfaceView);
        surfaceView.reset();
        host.reset();
    }

    void resized() override
    {
        surfaceView->setBounds(owner.getLocalBounds());
        pushGeometry();
    }

    void setVisible(bool visible) override { host->setVisible(visible); }

    void setFocused(bool focused) override { host->setFocused(focused); }

    bool takesSnapshots() const override { return true; }

    // A snapshot waits briefly for a frame rendered after it was asked for,
    // so a page that has just changed is caught after the change; a page
    // that is not repainting answers with the frame it last rendered.
    void takeSnapshot(WebView::SnapshotCallback callback) override
    {
        waitingSnapshots.push_back(std::move(callback));

        Threads::callAfter(freshFrameWait,
                           [token = std::weak_ptr<bool> {alive}, this]
                           {
                               if (!token.expired())
                                   deliverSnapshots();
                           });
    }

private:
    // On screen, WebKit's next frame waits for this one's present; anywhere
    // else (headless, hidden, not yet mapped) the frame clock paces it.
    void frameRendered(const WpeFrameBytes& frame)
    {
        lastFrame.store(frame.bgra, frame.width, frame.height, frame.stride);

        auto presenting = surfaceView->canPresent();
        host->setPresenting(presenting);

        if (presenting)
            surfaceView->frameArrived();

        deliverSnapshots();
    }

    void deliverSnapshots()
    {
        if (lastFrame.isEmpty() || waitingSnapshots.empty())
            return;

        auto png = Bytes {};
        auto error = std::string {};

        try
        {
            png = lastFrame.toImage().toPng();
        }
        catch (const std::exception& e)
        {
            error = e.what();
        }

        for (auto& callback: std::exchange(waitingSnapshots, {}))
            Threads::callAsync([callback, png, error] { callback(png, error); });
    }

    void pushGeometry()
    {
        if (host == nullptr)
            return;

        auto* window = linuxWindowForView(owner);
        auto scale = window != nullptr ? window->scale : linuxDefaultBackingScale;
        auto bounds = owner.getLocalBounds();

        host->resize(bounds.w, bounds.h, scale);
    }

    WebView& owner;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::unique_ptr<WpeViewHost> host;
    WpeFrame lastFrame;
    std::unique_ptr<WebViewSurface> surfaceView;
    std::vector<WebView::SnapshotCallback> waitingSnapshots;
};
} // namespace

LinuxWebViewBackend
    makeLinuxWebViewBackend(WebView& owner,
                            const WebEngine::CreateView& settings,
                            std::function<void(WebEngine::Event)> onEvent)
{
    ensureGLibPump();

    auto engine = std::make_unique<WebEngine::InProcessEngine>(
        WebEngine::Environment {wpeDisplay()});
    engine->onEvent = std::move(onEvent);
    engine->send(settings);

    auto backend = LinuxWebViewBackend {};

    if (auto* webView = static_cast<WebKitWebView*>(engine->webKitWebView()))
        backend.surface = std::make_unique<WpeSurface>(
            owner, webView, settings.transparentBackground);

    backend.engine = std::move(engine);
    return backend;
}

bool isLinuxWebViewRuntimeAvailable()
{
    return true;
}
} // namespace eacp::Graphics::detail
