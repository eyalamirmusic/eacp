#include <eacp/Core/Utils/WinInclude.h>

#include "NativeChildSurface.h"
#include "CompositionHostWindow-Windows.h"
#include "KeyForwarding-Windows.h"
#include "WindowGeometry-Windows.h"

#include <eacp/Core/Plugins/ModuleInfo.h>

namespace eacp::Graphics
{

namespace
{
const auto nativeChildClassNameStorage =
    Plugins::getUniqueWindowClassName(L"EACPNativeChildSurfaceClass");
const wchar_t* nativeChildClassName = nativeChildClassNameStorage.c_str();
bool nativeChildClassRegistered = false;

// The container's GWLP_USERDATA; its WM_NCDESTROY clears `hwnd`.
struct ContainerLink
{
    NativeChildSurface* surface = nullptr;
    HWND hwnd = nullptr;
};

ContainerLink* linkOf(HWND hwnd)
{
    return reinterpret_cast<ContainerLink*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

NativeChildSurface* surfaceOf(HWND hwnd)
{
    auto* link = linkOf(hwnd);
    return link != nullptr ? link->surface : nullptr;
}

bool offerUnhandledKey(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* surface = surfaceOf(hwnd);

    if (surface == nullptr)
        return false;

    return surface->onUnhandledKey(nativeKeyEventFrom(
        msg, wParam, lParam, static_cast<DWORD>(GetMessageTime())));
}

LRESULT CALLBACK nativeChildWindowProc(HWND hwnd,
                                       UINT msg,
                                       WPARAM wParam,
                                       LPARAM lParam)
{
    if (msg == WM_ERASEBKGND)
        return 1;

    constexpr auto dpiChangedAfterParent = UINT {0x02E3};

    if (msg == dpiChangedAfterParent)
    {
        if (auto* surface = surfaceOf(hwnd))
            surface->refreshPlacement();
    }

    if (msg == WM_NCDESTROY)
    {
        if (auto* link = linkOf(hwnd))
        {
            if (link->hwnd == hwnd)
                link->hwnd = nullptr;

            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
    }

    if (isPlainKeyMessage(msg) && offerUnhandledKey(hwnd, msg, wParam, lParam))
        return 0;

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void registerNativeChildClass()
{
    if (nativeChildClassRegistered)
        return;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = nativeChildWindowProc;
    wc.hInstance = (HINSTANCE) Plugins::getCurrentModuleHandle();
    wc.hCursor = nullptr;
    wc.hbrBackground = nullptr;
    wc.lpszClassName = nativeChildClassName;

    nativeChildClassRegistered = RegisterClassExW(&wc) != 0;
}

// In points.
Point originInHostWindow(View& view)
{
    auto origin = Point(0.f, 0.f);

    for (auto* current = &view; current != nullptr; current = current->getParent())
    {
        auto bounds = current->getBounds();
        origin.x += bounds.x;
        origin.y += bounds.y;
    }

    return origin;
}

bool isEffectivelyVisible(View& view)
{
    for (auto* current = &view; current != nullptr; current = current->getParent())
        if (!current->isVisible())
            return false;

    return true;
}
} // namespace

struct NativeChildSurface::Native
{
    explicit Native(NativeChildSurface& ownerToUse)
        : owner(&ownerToUse)
    {
        link.surface = owner;
    }

    ~Native() { destroyWindow(); }

    // Null until the view is in a Window or an EmbeddedView.
    HWND ensureWindow()
    {
        auto host = findHostHwndForView(owner);

        if (host == nullptr)
            return nullptr;

        if (link.hwnd == nullptr)
            createWindow(host);
        else if (GetParent(link.hwnd) != host)
            SetParent(link.hwnd, host);

        place();

        return link.hwnd;
    }

    void createWindow(HWND host)
    {
        registerNativeChildClass();

        auto style = DWORD {WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN};

        if (isEffectivelyVisible(*owner))
            style |= WS_VISIBLE;

        link.hwnd = CreateWindowExW(0,
                                    nativeChildClassName,
                                    L"",
                                    style,
                                    0,
                                    0,
                                    0,
                                    0,
                                    host,
                                    nullptr,
                                    (HINSTANCE) Plugins::getCurrentModuleHandle(),
                                    nullptr);

        if (link.hwnd != nullptr)
            SetWindowLongPtrW(
                link.hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&link));
    }

    void place()
    {
        auto hwnd = link.hwnd;

        if (hwnd == nullptr)
            return;

        auto size = owner->getLocalBounds();
        auto origin = originInHostWindow(*owner);
        auto pixels = detail::toPhysicalPixels(
            Rect {origin.x, origin.y, size.w, size.h}, dpiScale());

        SetWindowPos(hwnd,
                     nullptr,
                     pixels.left,
                     pixels.top,
                     pixels.right - pixels.left,
                     pixels.bottom - pixels.top,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
    }

    // Ignores EmbeddedView::setPixelsPerPoint.
    float dpiScale() const
    {
        if (auto host = findHostHwndForView(owner))
            return static_cast<float>(GetDpiForWindow(host)) / 96.f;

        return static_cast<float>(GetDpiForSystem()) / 96.f;
    }

    void setVisible(bool shouldBeVisible)
    {
        auto hwnd = link.hwnd;

        if (hwnd == nullptr)
            return;

        ShowWindow(hwnd, shouldBeVisible ? SW_SHOWNA : SW_HIDE);
    }

    // Unparents any foreign child first: only the container is destroyed.
    void destroyWindow()
    {
        auto hwnd = link.hwnd;

        if (hwnd == nullptr)
            return;

        while (auto child = GetWindow(hwnd, GW_CHILD))
        {
            ShowWindow(child, SW_HIDE);

            const auto detached = SetParent(child, nullptr) != nullptr;

            if (!detached)
                break;
        }

        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        DestroyWindow(hwnd);
        link.hwnd = nullptr;
    }

    NativeChildSurface* owner {};
    ContainerLink link;
};

NativeChildSurface::NativeChildSurface()
    : impl(*this)
{
}

NativeChildSurface::~NativeChildSurface() = default;

void* NativeChildSurface::getNativeParentHandle()
{
    auto* handle = impl->ensureWindow();
    reportBackingScale();

    return handle;
}

void NativeChildSurface::refreshPlacement()
{
    impl->ensureWindow();
    reportBackingScale();
}

void NativeChildSurface::resized()
{
    View::resized();
    refreshPlacement();
}

void NativeChildSurface::visibilityChanged(bool nowVisible)
{
    impl->setVisible(nowVisible);
}

void NativeChildSurface::backingScaleChanged()
{
    View::backingScaleChanged();
    refreshPlacement();
}

float NativeChildSurface::currentBackingScale() const
{
    return impl->dpiScale();
}

} // namespace eacp::Graphics
