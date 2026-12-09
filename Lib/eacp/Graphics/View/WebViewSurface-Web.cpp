#include "WebViewSurface-Web.h"

#include "View.h"
#include "../Helpers/AnimationFrame-Web.h"
#include "../Window/WebWindowSystem-Web.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace eacp::Graphics
{
namespace
{
int webViewRoundToPixels(float points, float scale)
{
    return std::max((int) std::lround(points * scale), 1);
}

std::string webViewCanvasSelector(int windowId)
{
    auto* text = eacp_web_view_canvas_create(windowId);

    if (text == nullptr)
        return {};

    auto selector = std::string(text);
    std::free(text);
    return selector;
}

class WebViewSurfaceNative : public ViewSurfaceNative
{
public:
    WebViewSurfaceNative(View& viewToUse,
                         WebWindowSurface& windowToUse,
                         ViewSurface& recordToUse)
        : view(viewToUse)
        , window(windowToUse)
        , record(recordToUse)
    {
    }

    ~WebViewSurfaceNative() override
    {
        if (!selector.empty())
            eacp_web_view_canvas_destroy(window.windowId, selector.c_str());
    }

    bool create()
    {
        selector = webViewCanvasSelector(window.windowId);

        if (selector.empty())
            return false;

        record.handle = {NativeSurfaceHandle::Kind::Web,
                         nullptr,
                         (void*) selector.c_str(),
                         (uint32_t) window.windowId};

        applyGeometry();
        return true;
    }

    bool applyGeometry() override
    {
        auto bounds = view.getBounds();
        auto origin = linuxViewOriginInWindow(view);
        auto scale = window.scale;
        auto pixelWidth = webViewRoundToPixels(bounds.w, scale);
        auto pixelHeight = webViewRoundToPixels(bounds.h, scale);

        eacp_web_view_canvas_set_geometry(window.windowId,
                                          selector.c_str(),
                                          origin.x,
                                          origin.y,
                                          bounds.w,
                                          bounds.h,
                                          pixelWidth,
                                          pixelHeight);

        auto changed = pixelWidth != record.pixelWidth
                       || pixelHeight != record.pixelHeight || scale != record.scale;

        record.pixelWidth = pixelWidth;
        record.pixelHeight = pixelHeight;
        record.scale = scale;

        return changed;
    }

    void placeAbove(const NativeSurfaceHandle& sibling) override
    {
        if (sibling.kind != NativeSurfaceHandle::Kind::Web
            || sibling.surface == nullptr)
            return;

        eacp_web_view_canvas_place_above(window.windowId,
                                         selector.c_str(),
                                         static_cast<const char*>(sibling.surface));
    }

    // Answered from inside the browser's frame callback, which is where a
    // canvas is best drawn.
    void requestFrame() override
    {
        record.frameCallbackPending = true;

        frame.request(
            [this]
            {
                record.frameCallbackPending = false;
                record.onFrameDone();
            });
    }

private:
    View& view;
    WebWindowSurface& window;
    ViewSurface& record;

    // "#eacp-canvas-1-view-2". Never reassigned once set, since the record's
    // handle points into it until its onLost.
    std::string selector;

    AnimationFrame frame;
};

class WebViewSurfaceBackend : public ViewSurfaceBackend
{
public:
    explicit WebViewSurfaceBackend(WebWindowSurface& windowToUse)
        : window(windowToUse)
    {
    }

    std::unique_ptr<ViewSurfaceNative> createSurface(View& view,
                                                     ViewSurface& record) override
    {
        auto native = std::make_unique<WebViewSurfaceNative>(view, window, record);

        if (!native->create())
            return {};

        return native;
    }

private:
    WebWindowSurface& window;
};
} // namespace

std::unique_ptr<ViewSurfaceBackend>
    makeWebViewSurfaceBackend(WebWindowSurface& window)
{
    return std::make_unique<WebViewSurfaceBackend>(window);
}
} // namespace eacp::Graphics
