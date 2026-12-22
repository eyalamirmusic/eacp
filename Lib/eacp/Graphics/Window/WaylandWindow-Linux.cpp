#include "WaylandWindow-Linux.h"

#include "WaylandDisplay-Linux.h"
#include "WaylandInput-Linux.h"

#include <algorithm>
#include <cmath>

namespace eacp::Graphics
{
namespace
{
struct WaylandWindowNative final
    : LinuxWindowNative
    , WaylandWindowSurface
{
    WaylandWindowNative(const WindowOptions& options, WindowEvents& events)
        : state(*this, options, events)
    {
        state.unmap = [this] { unmap(); };

        onKeyboardFocus = [this](bool focused) { state.setActive(focused); };
        onConnectionLost = [this] { connectionLost(); };

        createSurface();
    }

    ~WaylandWindowNative() override
    {
        linuxUnbindWindow(*this);

        destroyFrame();

        if (auto* connection = waylandDisplay())
        {
            if (auto* seatInput = connection->getInput())
                seatInput->windowDestroyed(*this);

            if (getSurface() != nullptr)
                connection->unregisterSurface(getSurface());
        }

        buffer.destroy();

        if (fractionalScale != nullptr)
            wp_fractional_scale_v1_destroy(fractionalScale);

        if (viewport != nullptr)
            wp_viewport_destroy(viewport);

        if (getSurface() != nullptr)
            wl_surface_destroy(getSurface());
    }

    void createSurface()
    {
        auto* connection = waylandDisplay();

        if (connection == nullptr || connection->getCompositor() == nullptr)
            return;

        setSurface(wl_compositor_create_surface(connection->getCompositor()));

        auto* surface = getSurface();

        if (surface == nullptr)
            return;

        wl_surface_add_listener(surface, &surfaceListener(), this);
        connection->registerSurface({surface, this, nullptr});

        if (auto* viewporter = connection->getViewporter())
            viewport = wp_viewporter_get_viewport(viewporter, surface);

        if (auto* scales = connection->getFractionalScales())
        {
            fractionalScale =
                wp_fractional_scale_manager_v1_get_fractional_scale(scales, surface);
            wp_fractional_scale_v1_add_listener(
                fractionalScale, &fractionalScaleListener(), this);
        }

        scale = connection->getFallbackScale();
    }

    void createFrame()
    {
        auto* connection = waylandDisplay();

        if (frame != nullptr || getSurface() == nullptr || connection == nullptr)
            return;

        auto* decorations = connection->getDecorations();

        if (decorations == nullptr)
            return;

        if (buffer.get() != nullptr)
        {
            wl_surface_attach(getSurface(), nullptr, 0, 0);
            wl_surface_commit(getSurface());
            buffer.destroy();
        }

        frame = libdecor_decorate(decorations, getSurface(), &frameListener(), this);

        if (frame == nullptr)
            return;

        libdecor_frame_set_title(frame, state.title.c_str());
        libdecor_frame_set_app_id(frame, state.appId.c_str());

        if (state.minWidth > 0 || state.minHeight > 0 || contentTop > 0.f)
            libdecor_frame_set_min_content_size(
                frame, state.minimumSurfaceWidth(), state.minimumSurfaceHeight());

        if (!state.resizable)
        {
            libdecor_frame_unset_capabilities(
                frame,
                (enum libdecor_capabilities)(LIBDECOR_ACTION_RESIZE
                                             | LIBDECOR_ACTION_FULLSCREEN));

            auto width = std::max((int) std::lround(contentSize.x), 1);
            auto height = std::max((int) std::lround(contentSize.y), 1);

            libdecor_frame_set_min_content_size(frame, width, height);
            libdecor_frame_set_max_content_size(frame, width, height);
        }

        if (!state.closable)
            libdecor_frame_unset_capabilities(frame, LIBDECOR_ACTION_CLOSE);

        if (!state.miniaturizable)
            libdecor_frame_unset_capabilities(frame, LIBDECOR_ACTION_MINIMIZE);

        if (state.fullScreenRequested)
            libdecor_frame_set_fullscreen(frame, nullptr);

        libdecor_frame_map(frame);
        connection->flush();
    }

    void destroyFrame()
    {
        if (frame == nullptr)
            return;

        libdecor_frame_unref(frame);
        frame = nullptr;
    }

    void configure(libdecor_configuration* configuration)
    {
        auto width = std::max((int) std::lround(floatingSize.x), 1);
        auto height = std::max((int) std::lround(floatingSize.y), 1);

        auto proposedWidth = 0;
        auto proposedHeight = 0;

        if (libdecor_configuration_get_content_size(
                configuration, frame, &proposedWidth, &proposedHeight))
        {
            width = proposedWidth;
            height = proposedHeight;
        }

        auto windowState = LIBDECOR_WINDOW_STATE_NONE;
        auto hasWindowState =
            libdecor_configuration_get_window_state(configuration, &windowState);

        auto bounded =
            (windowState
             & (LIBDECOR_WINDOW_STATE_MAXIMIZED | LIBDECOR_WINDOW_STATE_FULLSCREEN))
            != 0;

        const auto proposed = std::pair {width, height};
        state.applyConstraints(width, height, bounded);

        auto maximised = (windowState & LIBDECOR_WINDOW_STATE_MAXIMIZED) != 0;

        if (maximised && std::pair {width, height} != proposed)
        {
            libdecor_frame_unset_maximized(frame);
            return;
        }

        auto* configuring = frame;

        auto* newState = libdecor_state_new(width, height);
        libdecor_frame_commit(frame, newState, configuration);
        libdecor_state_free(newState);

        if (hasWindowState)
        {
            state.maximized = (windowState & LIBDECOR_WINDOW_STATE_MAXIMIZED) != 0;
            state.fullScreen = (windowState & LIBDECOR_WINDOW_STATE_FULLSCREEN) != 0;
            state.setActive((windowState & LIBDECOR_WINDOW_STATE_ACTIVE) != 0);
        }

        state.resizeTo({(float) width, (float) height});

        const auto appHandlerUnmappedWindow = frame != configuring;

        if (appHandlerUnmappedWindow)
            return;

        if (libdecor_frame_is_floating(frame))
            floatingSize = contentSize;

        present();

        if (!mapped)
        {
            mapped = true;
            state.notifyHostVisibility(true);
        }

        if (contentView != nullptr)
            linuxWindowSurfaceStateChanged(*contentView);
    }

    void decorationsChanged()
    {
        if (mapped)
        {
            present();
            return;
        }

        if (auto* surface = getSurface())
            wl_surface_commit(surface);
    }

    void present()
    {
        auto* connection = waylandDisplay();
        auto* surface = getSurface();

        if (surface == nullptr || connection == nullptr)
            return;

        auto width = std::max((int) std::lround(contentSize.x), 1);
        auto height = std::max((int) std::lround(contentSize.y), 1);

        if (viewport != nullptr)
        {
            if (buffer.get() == nullptr)
                buffer.create(connection->getShm(), 1, 1, state.background);

            wp_viewport_set_destination(viewport, width, height);
        }
        else if (buffer.getWidth() != width || buffer.getHeight() != height)
        {
            buffer.create(connection->getShm(), width, height, state.background);
        }

        if (buffer.get() == nullptr)
            return;

        applyOpaqueRegion(width, height);

        wl_surface_attach(surface, buffer.get(), 0, 0);
        wl_surface_damage_buffer(surface, 0, 0, INT32_MAX, INT32_MAX);
        wl_surface_commit(surface);

        connection->flush();
    }

    void applyOpaqueRegion(int width, int height)
    {
        auto* connection = waylandDisplay();

        if (connection == nullptr || connection->getCompositor() == nullptr)
            return;

        if (state.transparent)
        {
            wl_surface_set_opaque_region(getSurface(), nullptr);
            return;
        }

        auto* region = wl_compositor_create_region(connection->getCompositor());
        wl_region_add(region, 0, 0, width, height);
        wl_surface_set_opaque_region(getSurface(), region);
        wl_region_destroy(region);
    }

    void setVisible(bool shouldBeVisible) override
    {
        if (getSurface() == nullptr)
            return;

        if (shouldBeVisible)
        {
            createFrame();
            return;
        }

        if (mapped || frame != nullptr)
            unmap();
    }

    void unmap()
    {
        auto wasMapped = mapped;
        mapped = false;

        if (wasMapped)
            state.fullScreenRequested = state.fullScreen;

        if (contentView != nullptr)
            linuxWindowSurfaceStateChanged(*contentView);

        destroyFrame();
        state.setActive(false);

        wl_surface_attach(getSurface(), nullptr, 0, 0);
        wl_surface_commit(getSurface());
        buffer.destroy();

        if (auto* connection = waylandDisplay())
            connection->flush();

        if (wasMapped)
            state.notifyHostVisibility(false);
    }

    void setSize(Point newSize) override
    {
        if (state.hasSystemManagedSize())
            return;

        auto width = std::max((int) std::lround(newSize.x), 1);
        auto height = std::max((int) std::lround(newSize.y), 1);

        if (frame != nullptr)
        {
            if (!state.resizable)
            {
                libdecor_frame_set_min_content_size(frame, width, height);
                libdecor_frame_set_max_content_size(frame, width, height);
            }

            if (mapped)
            {
                auto* newState = libdecor_state_new(width, height);
                libdecor_frame_commit(frame, newState, nullptr);
                libdecor_state_free(newState);
            }
        }

        state.resizeTo({(float) width, (float) height});
        floatingSize = contentSize;

        if (mapped)
            present();
    }

    void setTitle(const std::string& newTitle) override
    {
        state.title = newTitle;

        if (frame != nullptr)
            libdecor_frame_set_title(frame, state.title.c_str());
    }

    // The wl_surface; null when no compositor was reached.
    void* getHandle() override { return getSurface(); }

    void minimize() override
    {
        if (frame != nullptr)
            libdecor_frame_set_minimized(frame);
    }

    void toggleMaximize() override
    {
        if (frame == nullptr)
            return;

        if (state.maximized)
            libdecor_frame_unset_maximized(frame);
        else if (state.resizable && !state.aspectRatioHint)
            libdecor_frame_set_maximized(frame);
    }

    void setFullScreen(bool shouldBeFullScreen) override
    {
        state.fullScreenRequested = shouldBeFullScreen;

        if (frame == nullptr)
            return;

        if (shouldBeFullScreen)
            libdecor_frame_set_fullscreen(frame, nullptr);
        else
            libdecor_frame_unset_fullscreen(frame);

        if (auto* connection = waylandDisplay())
            connection->flush();
    }

    void connectionLost()
    {
        auto wasMapped = mapped;
        mapped = false;

        if (contentView != nullptr)
            linuxWindowSurfaceStateChanged(*contentView);

        destroyFrame();
        state.setActive(false);
        buffer.destroy();

        if (fractionalScale != nullptr)
        {
            wp_fractional_scale_v1_destroy(fractionalScale);
            fractionalScale = nullptr;
        }

        if (viewport != nullptr)
        {
            wp_viewport_destroy(viewport);
            viewport = nullptr;
        }

        if (getSurface() != nullptr)
        {
            wl_surface_destroy(getSurface());
            setSurface(nullptr);
        }

        if (wasMapped)
            state.notifyHostVisibility(false);
    }

    void scaleChanged(float newScale)
    {
        if (newScale <= 0.f || newScale == scale)
            return;

        scale = newScale;

        if (contentView == nullptr)
            return;

        linuxWindowSurfaceStateChanged(*contentView);
        notifyBackingScaleChanged(*contentView);

        if (menuBarView != nullptr)
            notifyBackingScaleChanged(*menuBarView);
    }

    void sizeHintsChanged() override
    {
        if (frame == nullptr)
            return;

        if (state.resizable)
        {
            libdecor_frame_set_min_content_size(
                frame, state.minimumSurfaceWidth(), state.minimumSurfaceHeight());
            return;
        }

        auto pinned = state.surfaceSizeFor(state.getContentSize());
        auto width = std::max((int) std::lround(pinned.x), 1);
        auto height = std::max((int) std::lround(pinned.y), 1);

        libdecor_frame_set_min_content_size(frame, width, height);
        libdecor_frame_set_max_content_size(frame, width, height);
    }

    void setMouseLocked(bool locked) override
    {
        mouseLockIntent = locked;

        if (auto* connection = waylandDisplay())
            if (auto* seatInput = connection->getInput())
                seatInput->updateMouseLock(*this);
    }

    bool isKeyPressed(uint16_t nativeKeyCode) override
    {
        if (auto* seatInput = focusedInput())
            return seatInput->isKeyPressed(nativeKeyCode);

        return false;
    }

    ModifierKeys getModifiers() override
    {
        if (auto* seatInput = focusedInput())
            return seatInput->getModifiers();

        return {};
    }

    WaylandInput* focusedInput() const
    {
        auto* connection = waylandDisplay();

        if (connection == nullptr)
            return nullptr;

        auto* seatInput = connection->getInput();

        if (seatInput == nullptr || seatInput->getKeyboardFocus() != this)
            return nullptr;

        return seatInput;
    }

    LinuxWindowState& getState() override { return state; }

    static WaylandWindowNative& self(void* data)
    {
        return *static_cast<WaylandWindowNative*>(data);
    }

    static libdecor_frame_interface& frameListener()
    {
        static auto table = []
        {
            auto built = libdecor_frame_interface {};

            built.configure = [](libdecor_frame* from,
                                 libdecor_configuration* configuration,
                                 void* data)
            {
                if (from == self(data).frame)
                    self(data).configure(configuration);
            };

            built.close = [](libdecor_frame* from, void* data)
            {
                if (from == self(data).frame)
                    self(data).state.closeRequested();
            };

            built.commit = [](libdecor_frame*, void* data)
            { self(data).decorationsChanged(); };

            built.dismiss_popup = [](libdecor_frame*, const char*, void*) {};

            return built;
        }();

        return table;
    }

    static const wp_fractional_scale_v1_listener& fractionalScaleListener()
    {
        static const wp_fractional_scale_v1_listener table {
            .preferred_scale =
                [](void* data, wp_fractional_scale_v1*, uint32_t scale120)
            { self(data).scaleChanged((float) scale120 / 120.f); },
        };

        return table;
    }

    static const wl_surface_listener& surfaceListener()
    {
        static const wl_surface_listener table {
            .enter =
                [](void* data, wl_surface*, wl_output*)
            {
                auto& window = self(data);

                if (window.fractionalScale == nullptr)
                    if (auto* connection = waylandDisplay())
                        window.scaleChanged(connection->getFallbackScale());
            },
            .leave = [](void*, wl_surface*, wl_output*) {},
            .preferred_buffer_scale =
                [](void* data, wl_surface*, int32_t factor)
            {
                if (self(data).fractionalScale == nullptr)
                    self(data).scaleChanged((float) std::max(factor, 1));
            },
            .preferred_buffer_transform = [](void*, wl_surface*, uint32_t) {},
        };

        return table;
    }

    LinuxWindowState state;

    // Not maximised, full screen or tiled.
    Point floatingSize = contentSize;

    libdecor_frame* frame = nullptr;
    wp_viewport* viewport = nullptr;
    wp_fractional_scale_v1* fractionalScale = nullptr;
    WaylandShmBuffer buffer;
};
} // namespace

std::unique_ptr<LinuxWindowNative>
    makeWaylandWindowNative(const WindowOptions& options, WindowEvents& events)
{
    return std::make_unique<WaylandWindowNative>(options, events);
}
} // namespace eacp::Graphics
