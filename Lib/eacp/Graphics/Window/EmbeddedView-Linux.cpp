#include "EmbeddedView.h"

#include "../View/View.h"
#include "X11Connection-Linux.h"
#include "X11Input-Linux.h"

#include <eacp/Core/Threads/EventLoop.h>

#include <algorithm>
#include <cmath>

namespace eacp::Graphics
{
namespace
{
struct X11PixelRect
{
    int x = 0;
    int y = 0;
    int width = 1;
    int height = 1;

    bool operator==(const X11PixelRect&) const = default;
};

X11PixelRect x11PixelsCovering(const Rect& bounds, float scale)
{
    const auto left = std::floor(bounds.x * scale);
    const auto top = std::floor(bounds.y * scale);
    const auto right = std::ceil((bounds.x + bounds.w) * scale);
    const auto bottom = std::ceil((bounds.y + bounds.h) * scale);

    return {(int) left,
            (int) top,
            std::max((int) (right - left), 1),
            std::max((int) (bottom - top), 1)};
}

void x11NotifyEmbeddedVisibility(View* view, bool visible)
{
    if (view == nullptr)
        return;

    view->hostWindowVisibilityChanged(visible);

    for (auto* child: view->getSubviews())
        x11NotifyEmbeddedVisibility(child, visible);
}
} // namespace

struct EmbeddedView::Native final : X11WindowSurface
{
    Native(void* hostParentHandle, const Rect& initialBounds)
        : parent((xcb_window_t) reinterpret_cast<uintptr_t>(hostParentHandle))
        , bounds(initialBounds)
    {
        Threads::attachCurrentThreadAsMain();

        onConnectionLost = [this] { markWindowGone(); };

        pixels = x11PixelsCovering(bounds, scale);

        updateContentSize();

        createWindow();
    }

    ~Native() override
    {
        if (contentView != nullptr)
            linuxUnbindWindowFromContentView(*contentView);

        auto* connection = x11Connection();

        if (connection == nullptr)
            return;

        connection->unwatchForeignWindow(*this);

        if (getWindow() == XCB_NONE)
            return;

        if (auto* seatInput = connection->getInput())
            seatInput->windowDestroyed(*this);

        connection->unregisterWindow(getWindow());

        if (connection->isConnected())
        {
            xcb_destroy_window(connection->getConnection(), getWindow());
            connection->flush();
        }

        setWindow(XCB_NONE);
    }

    void createWindow()
    {
        auto* connection = x11Connection();

        if (connection == nullptr || !connection->isConnected()
            || parent == XCB_NONE)
            return;

        auto* xcb = connection->getConnection();

        readParentGeometry();

        auto window = xcb_generate_id(xcb);

        const uint32_t values[] = {XCB_BACK_PIXMAP_NONE,
                                   connection->getWindowEventMask()};

        xcb_create_window(xcb,
                          XCB_COPY_FROM_PARENT,
                          window,
                          parent,
                          x11ClampPosition(pixels.x),
                          x11ClampPosition(pixels.y),
                          x11ClampSize(pixels.width),
                          x11ClampSize(pixels.height),
                          0,
                          XCB_WINDOW_CLASS_INPUT_OUTPUT,
                          XCB_COPY_FROM_PARENT,
                          XCB_CW_BACK_PIXMAP | XCB_CW_EVENT_MASK,
                          values);

        setWindow(window);
        connection->registerWindow({window, this, nullptr});
        connection->selectPointerEvents(window);

        watchParent();
        updateContentSize();

        xcb_map_window(xcb, window);

        connection->flush();
    }

    void watchParent()
    {
        auto* connection = liveConnection();

        if (connection == nullptr || parent == XCB_NONE)
            return;

        if (connection->findWindow(parent).windowSurface == nullptr)
        {
            const uint32_t mask = XCB_EVENT_MASK_STRUCTURE_NOTIFY;

            xcb_change_window_attributes(
                connection->getConnection(), parent, XCB_CW_EVENT_MASK, &mask);
        }

        connection->watchForeignWindow({parent, this, nullptr});
    }

    void readParentGeometry()
    {
        auto* connection = liveConnection();

        if (connection == nullptr || !followingHost)
            return;

        auto* xcb = connection->getConnection();

        auto reply = x11Reply(
            xcb_get_geometry_reply(xcb, xcb_get_geometry(xcb, parent), nullptr));

        if (reply == nullptr)
            return;

        takePixelSize((int) reply->width, (int) reply->height);
    }

    X11Connection* liveConnection() const
    {
        auto* connection = x11Connection();

        if (connection == nullptr || !connection->isConnected())
            return nullptr;

        return connection;
    }

    bool isOurWindow(xcb_window_t window) const
    {
        return window != XCB_NONE && window == getWindow();
    }

    X11Input* seatFor(xcb_window_t eventWindow) const
    {
        return isOurWindow(eventWindow) ? seat() : nullptr;
    }

    void handleEvent(const xcb_generic_event_t& event) override
    {
        switch (event.response_type & ~0x80)
        {
            case XCB_MAP_NOTIFY:
                mapNotify(x11EventAs<xcb_map_notify_event_t>(event));
                break;

            case XCB_UNMAP_NOTIFY:
                unmapNotify(x11EventAs<xcb_unmap_notify_event_t>(event));
                break;

            case XCB_CONFIGURE_NOTIFY:
                configureNotify(x11EventAs<xcb_configure_notify_event_t>(event));
                break;

            case XCB_REPARENT_NOTIFY:
                reparentNotify(x11EventAs<xcb_reparent_notify_event_t>(event));
                break;

            case XCB_DESTROY_NOTIFY:
                destroyNotify(x11EventAs<xcb_destroy_notify_event_t>(event));
                break;

            case XCB_EXPOSE:
                expose(x11EventAs<xcb_expose_event_t>(event));
                break;

            case XCB_FOCUS_IN:
                focusChanged(x11EventAs<xcb_focus_in_event_t>(event), true);
                break;

            case XCB_FOCUS_OUT:
                focusChanged(x11EventAs<xcb_focus_out_event_t>(event), false);
                break;

            case XCB_KEY_PRESS:
            case XCB_KEY_RELEASE:
            {
                const auto& key = x11EventAs<xcb_key_press_event_t>(event);

                if (auto* seatInput = seatFor(key.event))
                    seatInput->keyChanged(
                        *this, key, (event.response_type & ~0x80) == XCB_KEY_PRESS);
                break;
            }

            case XCB_BUTTON_PRESS:
            case XCB_BUTTON_RELEASE:
            {
                const auto& button = x11EventAs<xcb_button_press_event_t>(event);

                if (auto* seatInput = seatFor(button.event))
                    seatInput->buttonChanged(*this,
                                             button,
                                             (event.response_type & ~0x80)
                                                 == XCB_BUTTON_PRESS);
                break;
            }

            case XCB_MOTION_NOTIFY:
            {
                const auto& motion = x11EventAs<xcb_motion_notify_event_t>(event);

                if (auto* seatInput = seatFor(motion.event))
                    seatInput->pointerMoved(*this, motion);
                break;
            }

            case XCB_ENTER_NOTIFY:
            {
                const auto& entered = x11EventAs<xcb_enter_notify_event_t>(event);

                if (auto* seatInput = seatFor(entered.event))
                    seatInput->pointerEntered(*this, entered);
                break;
            }

            case XCB_LEAVE_NOTIFY:
            {
                const auto& left = x11EventAs<xcb_leave_notify_event_t>(event);

                if (auto* seatInput = seatFor(left.event))
                    seatInput->pointerLeft(*this, left);
                break;
            }

            default:
                break;
        }
    }

    void mapNotify(const xcb_map_notify_event_t& event)
    {
        if (!isOurWindow(event.window) || mapped)
            return;

        mapped = true;

        contentStateChanged();
        x11NotifyEmbeddedVisibility(contentView, true);
    }

    void unmapNotify(const xcb_unmap_notify_event_t& event)
    {
        if (!isOurWindow(event.window) || !mapped)
            return;

        mapped = false;

        contentStateChanged();
        x11NotifyEmbeddedVisibility(contentView, false);
    }

    void configureNotify(const xcb_configure_notify_event_t& event)
    {
        if (event.window == parent)
        {
            if (followingHost)
                takeParentSize((int) event.width, (int) event.height);

            return;
        }

        if (isOurWindow(event.window))
            adoptChildGeometry({(int) event.x,
                                (int) event.y,
                                std::max((int) event.width, 1),
                                std::max((int) event.height, 1)});
    }

    void reparentNotify(const xcb_reparent_notify_event_t& event)
    {
        if (!isOurWindow(event.window) || event.parent == parent)
            return;

        if (auto* connection = x11Connection())
            connection->unwatchForeignWindow(*this);

        parent = event.parent;

        watchParent();

        readParentGeometry();
        applyGeometry();
    }

    void destroyNotify(const xcb_destroy_notify_event_t& event)
    {
        if (!isOurWindow(event.window))
            return;

        if (auto* connection = x11Connection())
        {
            connection->unwatchForeignWindow(*this);

            if (getWindow() != XCB_NONE)
                connection->unregisterWindow(getWindow());
        }

        inferiorsGone = true;

        markWindowGone();
    }

    void expose(const xcb_expose_event_t& event)
    {
        const auto isLastExposeInSeries = event.count == 0;

        if (!isLastExposeInSeries)
            return;

        auto* connection = x11Connection();

        if (connection == nullptr)
            return;

        if (auto* view = connection->findWindow(event.window).view)
            view->repaint();
    }

    void focusChanged(const xcb_focus_in_event_t& event, bool focused)
    {
        if (!isOurWindow(event.event))
            return;

        if (auto* seatInput = seat())
            seatInput->focusChanged(*this, event, focused);
    }

    void setContentView(View& view)
    {
        if (contentView == &view)
            return;

        if (contentView != nullptr)
            linuxUnbindWindowFromContentView(*contentView);

        contentView = &view;

        view.setBounds({0.f, 0.f, contentSize.x, contentSize.y});

        linuxBindWindowToContentView(view, *this);
    }

    void setVisible(bool shouldBeVisible)
    {
        auto* connection = liveConnection();

        if (connection == nullptr || getWindow() == XCB_NONE)
            return;

        if (shouldBeVisible)
        {
            xcb_map_window(connection->getConnection(), getWindow());
            connection->flush();
            return;
        }

        if (mapped)
        {
            mapped = false;

            contentStateChanged();
            x11NotifyEmbeddedVisibility(contentView, false);
        }

        xcb_unmap_window(connection->getConnection(), getWindow());
        connection->flush();
    }

    void stopFollowingHost() { followingHost = false; }

    void place(const Rect& newBounds)
    {
        bounds = newBounds;
        pixels = x11PixelsCovering(bounds, scale);

        applyGeometry();
    }

    void setScale(float pixelsPerPoint)
    {
        scale = pixelsPerPoint > 0.f ? pixelsPerPoint : linuxDefaultBackingScale;

        if (followingHost)
            bounds = {bounds.x,
                      bounds.y,
                      (float) pixels.width / scale,
                      (float) pixels.height / scale};
        else
            pixels = x11PixelsCovering(bounds, scale);

        applyGeometry();
    }

    void takeParentSize(int width, int height)
    {
        if (!takePixelSize(width, height))
            return;

        applyGeometry();
    }

    // True when anything moved.
    bool takePixelSize(int width, int height)
    {
        const auto wanted =
            X11PixelRect {0, 0, std::max(width, 1), std::max(height, 1)};

        if (wanted == pixels)
            return false;

        pixels = wanted;
        bounds = {
            0.f, 0.f, (float) pixels.width / scale, (float) pixels.height / scale};

        return true;
    }

    void adoptChildGeometry(const X11PixelRect& given)
    {
        if (given == pixels)
            return;

        pixels = given;

        bounds = {(float) pixels.x / scale,
                  (float) pixels.y / scale,
                  (float) pixels.width / scale,
                  (float) pixels.height / scale};

        updateContentSize();
    }

    void applyGeometry()
    {
        if (auto* connection = liveConnection();
            connection != nullptr && getWindow() != XCB_NONE)
        {
            const uint32_t values[] = {
                (uint32_t) (int32_t) x11ClampPosition(pixels.x),
                (uint32_t) (int32_t) x11ClampPosition(pixels.y),
                (uint32_t) x11ClampSize(pixels.width),
                (uint32_t) x11ClampSize(pixels.height)};

            xcb_configure_window(connection->getConnection(),
                                 getWindow(),
                                 XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y
                                     | XCB_CONFIG_WINDOW_WIDTH
                                     | XCB_CONFIG_WINDOW_HEIGHT,
                                 values);
            connection->flush();
        }

        updateContentSize();
    }

    void updateContentSize()
    {
        contentSize = {(float) pixels.width / scale, (float) pixels.height / scale};

        if (contentView == nullptr)
            return;

        contentView->setBounds({0.f, 0.f, contentSize.x, contentSize.y});

        linuxWindowSurfaceStateChanged(*contentView);
    }

    void contentStateChanged()
    {
        if (contentView != nullptr)
            linuxWindowSurfaceStateChanged(*contentView);
    }

    void markWindowGone()
    {
        auto wasMapped = mapped;
        mapped = false;

        contentStateChanged();

        if (auto* seatInput = seat())
            seatInput->windowDestroyed(*this);

        setWindow(XCB_NONE);

        if (wasMapped)
            x11NotifyEmbeddedVisibility(contentView, false);
    }

    static X11Input* seat()
    {
        auto* connection = x11Connection();

        return connection != nullptr ? connection->getInput() : nullptr;
    }

    xcb_window_t parent = XCB_NONE;

    // In points; follows the host until EmbeddedView::setBounds.
    Rect bounds;

    X11PixelRect pixels;

    bool followingHost = true;
};

EmbeddedView::EmbeddedView(void* hostParentHandle,
                           const EmbeddedViewOptions& optionsToUse)
    : bounds(0.f, 0.f, (float) optionsToUse.width, (float) optionsToUse.height)
    , impl(hostParentHandle, bounds)
{
}

EmbeddedView::~EmbeddedView() = default;

void EmbeddedView::setContentView(View& view)
{
    impl->setContentView(view);
}

void EmbeddedView::setBounds(const Rect& newBounds)
{
    bounds = newBounds;

    impl->stopFollowingHost();
    impl->place(bounds);
}

void EmbeddedView::setSize(int width, int height)
{
    bounds = bounds.withSize((float) width, (float) height);
    impl->place(bounds);
}

void EmbeddedView::setVisible(bool shouldBeVisible)
{
    visible = shouldBeVisible;
    impl->setVisible(shouldBeVisible);
}

void EmbeddedView::setPixelsPerPoint(float pixelsPerPoint)
{
    impl->setScale(pixelsPerPoint);
}

// The xcb_window_t as a pointer; null while there is no window.
void* EmbeddedView::getHandle()
{
    return reinterpret_cast<void*>((uintptr_t) impl->getWindow());
}
} // namespace eacp::Graphics
