#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp::Graphics
{
class View;

inline constexpr float linuxDefaultBackingScale = 1.0f;

void notifyBackingScaleChanged(View& view);

struct NativeSurfaceHandle
{
    enum class Kind
    {
        None,
        Wayland,
        X11,
        Android,
        Web
    };

    constexpr bool isValid() const { return kind != Kind::None; }

    Kind kind = Kind::None;

    // wl_display* or xcb_connection_t*, and null on Android and the web.
    void* connection = nullptr;

    // wl_surface* or ANativeWindow*, null on X11. On the web the canvas's CSS
    // selector as a const char*, valid until onLost.
    void* surface = nullptr;

    // xcb_window_t; on the web the window's id, never zero; zero elsewhere.
    uint32_t window = 0;
};

// Owned by the window backend; the presenter sets the hooks and draws.
struct ViewSurface
{
    // Kind::None while the view is not on a shown window.
    NativeSurfaceHandle handle;

    // Buffer size the window system expects; zero while there is no surface.
    int pixelWidth = 0;
    int pixelHeight = 0;

    // Pixels per point.
    float scale = linuxDefaultBackingScale;

    // A presenter may render fewer pixels than pixelWidth by pixelHeight.
    bool stretchesBuffer = false;

    std::function<void()> onAvailable = [] {};

    // Destroy the swapchain and VkSurfaceKHR here.
    std::function<void()> onLost = [] {};

    std::function<void()> onResized = [] {};
    std::function<void()> onRepaint = [] {};
    std::function<void()> onFrameDone = [] {};

    // Ticks even when nothing is presented. A second call while one is pending
    // does nothing.
    std::function<void()> requestFrameCallback = [] {};

    bool frameCallbackPending = false;
};

ViewSurface& requestViewSurface(View& view);
} // namespace eacp::Graphics
