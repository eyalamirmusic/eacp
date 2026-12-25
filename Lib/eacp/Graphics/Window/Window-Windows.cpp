#include <eacp/Core/Utils/WinInclude.h>

#include "Window.h"
#include "CompositionHostWindow-Windows.h"
#include "WindowGeometry-Windows.h"
#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/Plugins/ModuleInfo.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Strings.h>
#include "../Helpers/DarkMode-Windows.h"
#include "../Helpers/ImageConversion-Windows.h"
#include "../Helpers/SystemAppearance.h"
#include "../Helpers/SystemAppearanceChanges.h"
#include "../Menu/Win32Menu.h"

#include <dwmapi.h>
#pragma comment(lib, "Dwmapi.lib")

#include <cmath>

#include <algorithm>

namespace eacp::Graphics
{

static const std::wstring WINDOW_CLASS_NAME_STORAGE =
    eacp::Plugins::getUniqueWindowClassName(L"EACPWindowClass");
static const wchar_t* WINDOW_CLASS_NAME = WINDOW_CLASS_NAME_STORAGE.c_str();
static bool windowClassRegistered = false;

namespace
{
struct NonClientInsets
{
    int width;
    int height;
};

// In physical pixels; zero when WM_NCCALCSIZE gives the frame to the client.
NonClientInsets nonClientInsets(HWND hwnd, bool frameEaten = false)
{
    if (frameEaten)
        return {0, 0};

    auto dpi = GetDpiForWindow(hwnd);
    auto style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
    auto exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));

    RECT rect = {0, 0, 0, 0};
    AdjustWindowRectExForDpi(&rect, style, GetMenu(hwnd) != nullptr, exStyle, dpi);
    return {rect.right - rect.left, rect.bottom - rect.top};
}

// Keeps the frame's top-left.
void fitFrameSizeToConstraint(RECT& frame,
                              NonClientInsets insets,
                              float scale,
                              const SizeConstraint& constraint)
{
    auto available =
        Point {static_cast<float>(frame.right - frame.left - insets.width) / scale,
               static_cast<float>(frame.bottom - frame.top - insets.height) / scale};
    auto allowed = fitWithin(constraint, available);

    frame.right = frame.left + std::lround(allowed.x * scale) + insets.width;
    frame.bottom = frame.top + std::lround(allowed.y * scale) + insets.height;
}

POINT screenPointFromLParam(LPARAM lParam)
{
    return {static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
}

MONITORINFO monitorForRect(const RECT& rect)
{
    auto monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST);

    auto info = MONITORINFO {};
    info.cbSize = sizeof(info);

    if (monitor != nullptr && GetMonitorInfoW(monitor, &info))
        return info;

    info.rcMonitor =
        RECT {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    info.rcWork = info.rcMonitor;
    return info;
}

RECT workAreaForRect(const RECT& rect)
{
    return monitorForRect(rect).rcWork;
}

RECT workAreaForWindow(HWND hwnd)
{
    auto frame = RECT {};
    GetWindowRect(hwnd, &frame);
    return workAreaForRect(frame);
}

// In physical pixels.
LONG resizeBandThickness(HWND hwnd)
{
    auto dpi = GetDpiForWindow(hwnd);
    return GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
           + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

bool hasSystemManagedSize(HWND hwnd)
{
    return IsZoomed(hwnd) || IsIconic(hwnd);
}

constexpr DWORD dwmWindowCornerPreferenceAttribute = 33;
constexpr DWORD dwmCornerDoNotRound = 1;
constexpr DWORD dwmCornerRound = 2;

} // namespace

struct Window::Native
{
    Native(const WindowOptions& options, WindowEvents& eventsToUse)
        : quitCallback(options.effectiveOnQuit())
        , onResize(options.onResize)
        , sizeConstraint(options.effectiveSizeConstraint())
        , events(&eventsToUse)
        , minWidth(options.minWidth)
        , minHeight(options.minHeight)
        , hidesOnClose(options.hidesOnClose)
    {
        Threads::attachCurrentThreadAsMain();
        registerWindowClass();
        createWindow(options);
        host.initializeComposition(true);
        host.onContentResized = onResize;
    }

    ~Native()
    {
        detail::removeWin32MenuBar(host.hwnd);

        host.teardown();

        if (applicationIcon)
            DestroyIcon(applicationIcon);

        if (altTabIcon)
            DestroyIcon(altTabIcon);
    }

    static void registerWindowClass()
    {
        if (windowClassRegistered)
            return;

        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(WNDCLASSEXW);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = windowProc;
        wc.hInstance = (HINSTANCE) eacp::Plugins::getCurrentModuleHandle();
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = WINDOW_CLASS_NAME;
        wc.hIcon = embeddedApplicationIcon();

        windowClassRegistered = RegisterClassExW(&wc) != 0;
    }

    static RECT activeMonitorWorkArea()
    {
        auto cursor = POINT {};
        GetCursorPos(&cursor);

        auto monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);

        auto info = MONITORINFO {};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info))
            return info.rcWork;

        return RECT {
            0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }

    void createWindow(const WindowOptions& options)
    {
        DWORD style = WS_OVERLAPPEDWINDOW;

        host.transparentBackground = options.transparentBackground;

        if (options.flags.contains(WindowFlags::Borderless))
        {
            style = WS_POPUP;

            framelessRounded =
                options.cornerRadius.has_value() && !options.transparentBackground;
            framelessResizable = options.flags.contains(WindowFlags::Resizable)
                                 && !options.transparentBackground;
        }

        std::wstring wideTitle =
            options.showTitle ? Strings::widen(options.title) : std::wstring {};

        auto dpi = GetDpiForSystem();
        auto dpiScale = static_cast<float>(dpi) / 96.f;
        auto initialSize = options.effectiveInitialSize();
        auto physicalWidth = static_cast<int>(initialSize.x * dpiScale);
        auto physicalHeight = static_cast<int>(initialSize.y * dpiScale);

        RECT rect = {0, 0, physicalWidth, physicalHeight};
        AdjustWindowRectExForDpi(&rect, style, FALSE, 0, dpi);

        if (framelessRounded || framelessResizable)
            style |= WS_THICKFRAME;

        DWORD exStyle = options.alwaysOnTop ? WS_EX_TOPMOST : 0;
        if (options.ignoresMouseEvents)
            exStyle |= WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;

        if (options.transparentBackground)
            exStyle |= WS_EX_NOREDIRECTIONBITMAP;

        showWithoutActivating = options.showInactive;
        ignoresMouseEvents = options.ignoresMouseEvents;

        auto windowWidth = rect.right - rect.left;
        auto windowHeight = rect.bottom - rect.top;

        auto x = 0L;
        auto y = 0L;
        auto area = RECT {};

        if (options.initialPosition)
        {
            x = static_cast<LONG>(options.initialPosition->x * dpiScale);
            y = static_cast<LONG>(options.initialPosition->y * dpiScale);
            area = workAreaForRect(RECT {x, y, x + windowWidth, y + windowHeight});
        }
        else
        {
            area = activeMonitorWorkArea();
        }

        auto frame = RECT {x, y, x + windowWidth, y + windowHeight};
        detail::containWithinWorkArea(frame, area);

        const auto adjustedInsets = NonClientInsets {windowWidth - physicalWidth,
                                                     windowHeight - physicalHeight};
        fitFrameSizeToConstraint(frame, adjustedInsets, dpiScale, sizeConstraint);

        windowWidth = frame.right - frame.left;
        windowHeight = frame.bottom - frame.top;

        if (!options.initialPosition)
        {
            frame.left = area.left + ((area.right - area.left) - windowWidth) / 2;
            frame.top = area.top + ((area.bottom - area.top) - windowHeight) / 2;
        }

        host.hwnd =
            CreateWindowExW(exStyle,
                            WINDOW_CLASS_NAME,
                            wideTitle.c_str(),
                            style,
                            frame.left,
                            frame.top,
                            windowWidth,
                            windowHeight,
                            nullptr,
                            nullptr,
                            (HINSTANCE) eacp::Plugins::getCurrentModuleHandle(),
                            this);

        roundedCorners =
            options.cornerRadius.has_value() && !options.transparentBackground;

        if (host.hwnd && roundedCorners)
            applyRoundedCorners();

        if (host.hwnd)
        {
            ensureDarkModeAppInitialised();
            applyTitleBarTheme(host.hwnd, isSystemDarkMode());
        }

        if (host.hwnd)
            applyApplicationIcons(options);
    }

    // Shared: never pass to DestroyIcon.
    static HICON embeddedApplicationIcon()
    {
        constexpr auto appIconResourceId = 1;

        return LoadIconW((HINSTANCE) eacp::Plugins::getProductModuleHandle(),
                         MAKEINTRESOURCEW(appIconResourceId));
    }

    void applyApplicationIcons(const WindowOptions& options)
    {
        applicationIcon = toHIcon(options.applicationIcon());
        altTabIcon = toHIcon(options.altTabIcon());

        if (applicationIcon)
            SendMessageW(host.hwnd,
                         WM_SETICON,
                         ICON_SMALL,
                         reinterpret_cast<LPARAM>(applicationIcon));

        if (auto* bigIcon = altTabIcon ? altTabIcon : applicationIcon)
            SendMessageW(
                host.hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(bigIcon));

        if (applicationIcon || embeddedApplicationIcon()
            || eacp::Apps::getAppEnvironment().headless)
            return;

        LOG_ONCE("This app has no icon: set one with eacp_set_app_icon in "
                 "CMake, or provide WindowOptions::applicationIcon for a "
                 "dynamic one. The taskbar and Explorer show the generic icon.");
    }

    // At the system radius, on Windows 11 and later only.
    void applyRoundedCorners() const { applyCornerPreference(dwmCornerRound); }

    void applyCornerPreference(DWORD preference) const
    {
        DwmSetWindowAttribute(host.hwnd,
                              dwmWindowCornerPreferenceAttribute,
                              &preference,
                              sizeof(preference));
    }

    void setVisible(bool visible)
    {
        if (!host.hwnd || eacp::Apps::getAppEnvironment().headless)
            return;

        if (!visible)
        {
            ShowWindow(host.hwnd, SW_HIDE);
            return;
        }

        ShowWindow(host.hwnd, showWithoutActivating ? SW_SHOWNOACTIVATE : SW_SHOW);
    }

    void minimize()
    {
        if (!host.hwnd || eacp::Apps::getAppEnvironment().headless)
            return;

        ShowWindow(host.hwnd, SW_MINIMIZE);
    }

    void toggleMaximize()
    {
        if (!host.hwnd || eacp::Apps::getAppEnvironment().headless)
            return;

        ShowWindow(host.hwnd, IsZoomed(host.hwnd) ? SW_RESTORE : SW_MAXIMIZE);
    }

    void setFullScreen(bool shouldBeFullScreen)
    {
        if (!host.hwnd || eacp::Apps::getAppEnvironment().headless
            || fullScreen == shouldBeFullScreen)
            return;

        if (shouldBeFullScreen)
            enterFullScreen();
        else
            leaveFullScreen();
    }

    void enterFullScreen()
    {
        windowedPlacement.length = sizeof(windowedPlacement);

        if (!GetWindowPlacement(host.hwnd, &windowedPlacement))
            return;

        windowedStyle = GetWindowLongPtrW(host.hwnd, GWL_STYLE)
                        & ~static_cast<LONG_PTR>(WS_MAXIMIZE);

        // Before the style change, whose WM_NCCALCSIZE and hit test read it.
        fullScreen = true;

        SetWindowLongPtrW(host.hwnd,
                          GWL_STYLE,
                          windowedStyle
                              & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));

        if (roundedCorners)
            applyCornerPreference(dwmCornerDoNotRound);

        layOverMonitor(HWND_TOP, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }

    void leaveFullScreen()
    {
        fullScreen = false;

        SetWindowLongPtrW(host.hwnd, GWL_STYLE, windowedStyle);

        if (roundedCorners)
            applyRoundedCorners();

        SetWindowPlacement(host.hwnd, &windowedPlacement);
        SetWindowPos(host.hwnd,
                     nullptr,
                     0,
                     0,
                     0,
                     0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER
                         | SWP_FRAMECHANGED);
    }

    RECT fullScreenFrame(const RECT& monitor, float scale) const
    {
        auto frame = monitor;
        fitFrameToConstraint(frame, scale);

        auto width = frame.right - frame.left;
        auto height = frame.bottom - frame.top;

        frame.left = monitor.left + ((monitor.right - monitor.left) - width) / 2;
        frame.top = monitor.top + ((monitor.bottom - monitor.top) - height) / 2;
        frame.right = frame.left + width;
        frame.bottom = frame.top + height;

        return frame;
    }

    void layOverMonitor(HWND insertAfter, UINT flags) const
    {
        auto window = RECT {};
        GetWindowRect(host.hwnd, &window);

        auto frame =
            fullScreenFrame(monitorForRect(window).rcMonitor, host.getDpiScale());

        SetWindowPos(host.hwnd,
                     insertAfter,
                     frame.left,
                     frame.top,
                     frame.right - frame.left,
                     frame.bottom - frame.top,
                     flags);
    }

    void showWindow() const
    {
        if (host.hwnd)
        {
            ShowWindow(host.hwnd,
                       showWithoutActivating ? SW_SHOWNOACTIVATE : SW_SHOW);
            UpdateWindow(host.hwnd);
        }
    }

    void toFront() const
    {
        if (!host.hwnd || eacp::Apps::getAppEnvironment().headless)
            return;

        ShowWindow(host.hwnd, SW_SHOW);
        forceForeground(host.hwnd);
    }

    static void forceForeground(HWND hwnd)
    {
        auto foreground = GetForegroundWindow();
        auto thisThread = GetCurrentThreadId();
        auto foregroundThread =
            foreground ? GetWindowThreadProcessId(foreground, nullptr) : thisThread;

        auto attached = foregroundThread != thisThread
                        && AttachThreadInput(foregroundThread, thisThread, TRUE);

        BringWindowToTop(hwnd);
        auto tookForeground = SetForegroundWindow(hwnd);
        SetActiveWindow(hwnd);
        SetFocus(hwnd);

        if (attached)
            AttachThreadInput(foregroundThread, thisThread, FALSE);

        if (!tookForeground)
            raiseAboveOtherWindows(hwnd);
    }

    static void raiseAboveOtherWindows(HWND hwnd)
    {
        constexpr auto keepPlacement = SWP_NOMOVE | SWP_NOSIZE;
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, keepPlacement);
        SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, keepPlacement);
        FlashWindow(hwnd, TRUE);
    }

    void setTitle(const std::string& title) const
    {
        auto wideTitle = Strings::widen(title);
        SetWindowTextW(host.hwnd, wideTitle.c_str());
    }

    void setContentView(View* view)
    {
        host.attachContentView(view);

        if (host.hwnd && view && !eacp::Apps::getAppEnvironment().headless)
            showWindow();
    }

    static ResizeAxis resizeAxisForEdge(WPARAM edge)
    {
        if (edge == WMSZ_TOP || edge == WMSZ_BOTTOM)
            return ResizeAxis::Height;

        if (edge == WMSZ_LEFT || edge == WMSZ_RIGHT)
            return ResizeAxis::Width;

        return ResizeAxis::Both;
    }

    void dispatchWillResize(RECT* windowRect, WPARAM edge) const
    {
        auto insets = nonClientInsets(host.hwnd, eatsFrame());
        auto scale = host.getDpiScale();

        auto clientWidth = (windowRect->right - windowRect->left) - insets.width;
        auto clientHeight = (windowRect->bottom - windowRect->top) - insets.height;

        auto proposed = Point {static_cast<float>(clientWidth) / scale,
                               static_cast<float>(clientHeight) / scale};
        auto allowed = sizeConstraint({proposed, resizeAxisForEdge(edge)});

        auto newWindowWidth =
            static_cast<int>(std::lround(allowed.x * scale)) + insets.width;
        auto newWindowHeight =
            static_cast<int>(std::lround(allowed.y * scale)) + insets.height;

        if (edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT)
            windowRect->left = windowRect->right - newWindowWidth;
        else
            windowRect->right = windowRect->left + newWindowWidth;

        if (edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT)
            windowRect->top = windowRect->bottom - newWindowHeight;
        else
            windowRect->bottom = windowRect->top + newWindowHeight;
    }

    void applyMinTrackSize(MINMAXINFO* info) const
    {
        if (minWidth <= 0 && minHeight <= 0)
            return;

        auto insets = nonClientInsets(host.hwnd, eatsFrame());
        auto scale = host.getDpiScale();
        auto work = workAreaForWindow(host.hwnd);

        if (minWidth > 0)
            info->ptMinTrackSize.x =
                std::min(static_cast<LONG>(minWidth * scale) + insets.width,
                         work.right - work.left);
        if (minHeight > 0)
            info->ptMinTrackSize.y =
                std::min(static_cast<LONG>(minHeight * scale) + insets.height,
                         work.bottom - work.top);
    }

    LRESULT hitTestResizeBand(POINT screenPoint) const
    {
        if (fullScreen || hasSystemManagedSize(host.hwnd))
            return HTCLIENT;

        auto frame = RECT {};
        GetWindowRect(host.hwnd, &frame);

        return detail::resizeBandHitTest(
            frame, screenPoint, resizeBandThickness(host.hwnd));
    }

    void containWithinDisplay() const
    {
        if (!host.hwnd || hasSystemManagedSize(host.hwnd))
            return;

        if (fullScreen)
        {
            layOverMonitor(nullptr, SWP_NOZORDER | SWP_NOACTIVATE);
            return;
        }

        auto frame = RECT {};
        GetWindowRect(host.hwnd, &frame);

        auto contained = frame;
        detail::containWithinWorkArea(contained, workAreaForRect(frame));
        fitFrameToConstraint(contained, host.getDpiScale());

        if (EqualRect(&contained, &frame))
            return;

        SetWindowPos(host.hwnd,
                     nullptr,
                     contained.left,
                     contained.top,
                     contained.right - contained.left,
                     contained.bottom - contained.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }

    bool eatsFrame() const { return framelessRounded || framelessResizable; }

    void applyMaximizedWorkArea(MINMAXINFO* info) const
    {
        if (!eatsFrame())
            return;

        auto monitor = MonitorFromWindow(host.hwnd, MONITOR_DEFAULTTONEAREST);

        auto display = MONITORINFO {};
        display.cbSize = sizeof(display);

        if (monitor == nullptr || !GetMonitorInfoW(monitor, &display))
            return;

        info->ptMaxPosition = {display.rcWork.left - display.rcMonitor.left,
                               display.rcWork.top - display.rcMonitor.top};
        info->ptMaxSize = {display.rcWork.right - display.rcWork.left,
                           display.rcWork.bottom - display.rcWork.top};
    }

    void fitFrameToConstraint(RECT& frame, float scale) const
    {
        fitFrameSizeToConstraint(
            frame, nonClientInsets(host.hwnd, eatsFrame()), scale, sizeConstraint);
    }

    // Call after applyMaximizedWorkArea.
    void applyMaximizedConstraint(MINMAXINFO* info) const
    {
        auto frame = RECT {0, 0, info->ptMaxSize.x, info->ptMaxSize.y};
        fitFrameToConstraint(frame, host.getDpiScale());

        auto width = frame.right - frame.left;
        auto height = frame.bottom - frame.top;

        info->ptMaxPosition.x += (info->ptMaxSize.x - width) / 2;
        info->ptMaxPosition.y += (info->ptMaxSize.y - height) / 2;
        info->ptMaxSize = {width, height};
    }

    bool isKeyPressed(uint16_t vk) const { return host.isKeyPressed(vk); }
    ModifierKeys getModifiers() const { return host.getModifiers(); }

    static LRESULT CALLBACK windowProc(HWND hwnd,
                                       UINT msg,
                                       WPARAM wParam,
                                       LPARAM lParam);

    CompositionHostWindow host;
    HICON applicationIcon = nullptr;
    HICON altTabIcon = nullptr;
    Callback quitCallback = [] {};

    // In points.
    Point getPosition() const
    {
        if (host.hwnd == nullptr)
            return {};

        auto frame = RECT {};
        GetWindowRect(host.hwnd, &frame);

        auto scale = host.getDpiScale();
        return {static_cast<float>(frame.left / scale),
                static_cast<float>(frame.top / scale)};
    }

    void setPosition(Point position)
    {
        if (host.hwnd == nullptr)
            return;

        auto scale = host.getDpiScale();

        SetWindowPos(host.hwnd,
                     nullptr,
                     static_cast<int>(position.x * scale),
                     static_cast<int>(position.y * scale),
                     0,
                     0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    Point getSize() const
    {
        if (host.hwnd == nullptr)
            return {};

        auto client = RECT {};
        GetClientRect(host.hwnd, &client);

        auto scale = host.getDpiScale();
        return {static_cast<float>(client.right - client.left) / scale,
                static_cast<float>(client.bottom - client.top) / scale};
    }

    // Content points, already constrained; ignored while full screen.
    void setSize(Point size)
    {
        if (host.hwnd == nullptr || fullScreen)
            return;

        auto insets = nonClientInsets(host.hwnd, eatsFrame());
        auto scale = host.getDpiScale();

        SetWindowPos(host.hwnd,
                     nullptr,
                     0,
                     0,
                     static_cast<int>(std::lround(size.x * scale)) + insets.width,
                     static_cast<int>(std::lround(size.y * scale)) + insets.height,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    ResizeCallback onResize;
    SizeConstraint sizeConstraint;
    WindowEvents* events = nullptr;
    int minWidth = 0;
    int minHeight = 0;
    bool hidesOnClose = false;
    bool showWithoutActivating = false;
    bool ignoresMouseEvents = false;
    bool framelessRounded = false;
    bool framelessResizable = false;
    bool roundedCorners = false;

    bool fullScreen = false;
    LONG_PTR windowedStyle = 0;
    WINDOWPLACEMENT windowedPlacement {};
};

LRESULT CALLBACK Window::Native::windowProc(HWND hwnd,
                                            UINT msg,
                                            WPARAM wParam,
                                            LPARAM lParam)
{
    Native* self = nullptr;

    if (msg == WM_NCCREATE)
    {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Native*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->host.hwnd = hwnd;
    }
    else
    {
        self = reinterpret_cast<Native*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (!self)
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg)
    {
        case WM_NCCALCSIZE:
            if (wParam && self->eatsFrame())
                return 0;
            break;

        case WM_NCHITTEST:
            if (self->ignoresMouseEvents)
                return HTTRANSPARENT;

            if (self->framelessResizable)
                return self->hitTestResizeBand(screenPointFromLParam(lParam));

            if (self->eatsFrame())
                return HTCLIENT;
            break;

        case WM_ACTIVATE:
            if (self->events)
                self->events->input.activationChanged(LOWORD(wParam) != WA_INACTIVE);

            if (self->events && self->events->onActivationChanged)
                self->events->onActivationChanged(LOWORD(wParam) != WA_INACTIVE);
            break;

        case WM_MOVE:
            if (self->events != nullptr)
                self->events->onMoved(self->getPosition());
            break;

        case WM_CLOSE:
            if (self->hidesOnClose)
            {
                ShowWindow(hwnd, SW_HIDE);

                // After the hide, so isVisible() is false inside onHidden.
                if (self->events != nullptr)
                    self->events->onHidden();

                return 0;
            }

            self->quitCallback();
            return 0;

        case WM_DESTROY:
            return 0;

        case WM_GETMINMAXINFO:
        {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            self->applyMinTrackSize(info);
            self->applyMaximizedWorkArea(info);
            self->applyMaximizedConstraint(info);
            return 0;
        }

        case WM_DISPLAYCHANGE:
            self->containWithinDisplay();
            break;

        case WM_SIZING:
            self->dispatchWillResize(reinterpret_cast<RECT*>(lParam), wParam);
            return TRUE;

        case WM_SETTINGCHANGE:
            if (isThemeChangeMessage(lParam))
            {
                applyTitleBarTheme(hwnd, isSystemDarkMode());
                InvalidateRect(hwnd, nullptr, TRUE);
                systemAppearanceAnnouncements().trigger();
            }
            break;

        case WM_DPICHANGED:
        {
            auto frame = *reinterpret_cast<RECT*>(lParam);
            auto newScale = static_cast<float>(HIWORD(wParam)) / 96.f;

            if (self->fullScreen)
            {
                frame =
                    self->fullScreenFrame(monitorForRect(frame).rcMonitor, newScale);
            }
            else
            {
                detail::containWithinWorkArea(frame, workAreaForRect(frame));
                self->fitFrameToConstraint(frame, newScale);
            }

            SetWindowPos(hwnd,
                         nullptr,
                         frame.left,
                         frame.top,
                         frame.right - frame.left,
                         frame.bottom - frame.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);

            self->host.rescaleRootVisualToDpi();
            self->host.ensureAllLayersRendered(self->host.contentView);
            repaintViewTree(self->host.contentView);
            return 0;
        }
    }

    const auto isMenuCommand =
        msg == WM_COMMAND && HIWORD(wParam) == 0 && lParam == 0;

    if (isMenuCommand && detail::handleWin32MenuCommand(hwnd, LOWORD(wParam)))
        return 0;

    const auto isMenuBarPopup = msg == WM_INITMENUPOPUP && HIWORD(lParam) == FALSE;

    if (isMenuBarPopup)
        detail::updateWin32MenuEnabledState(hwnd);

    if (auto result = self->host.handleCommonMessage(msg, wParam, lParam))
        return *result;

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

Window::Window(const WindowOptions& optionsToUse)
    : options(optionsToUse)
    , impl(optionsToUse, events)
{
}

Window::~Window() = default;

void Window::setTitle(const std::string& title)
{
    impl->setTitle(title);
}

void* Window::getHandle()
{
    return impl->host.hwnd;
}

void* Window::getContentViewHandle()
{
    return impl->host.hwnd;
}

void Window::setContentView(View& view)
{
    contentLink.attach(&view, this);
    impl->setContentView(&view);
}

void Window::toFront()
{
    impl->toFront();
}

void Window::setVisible(bool visible)
{
    impl->setVisible(visible);
}

bool Window::isVisible()
{
    return impl->host.hwnd && IsWindowVisible(impl->host.hwnd);
}

void Window::minimize()
{
    impl->minimize();
}

void Window::toggleMaximize()
{
    impl->toggleMaximize();
}

void Window::setFullScreen(bool shouldBeFullScreen)
{
    impl->setFullScreen(shouldBeFullScreen);
}

bool Window::isFullScreen() const
{
    return impl->fullScreen;
}

void Window::setMouseLocked(bool locked)
{
    impl->host.setMouseLocked(locked);
}

Point Window::getPosition() const
{
    return impl->getPosition();
}

void Window::setPosition(Point position)
{
    impl->setPosition(position);
}

Point Window::getSize() const
{
    return impl->getSize();
}

void Window::setSize(Point size)
{
    impl->setSize(options.effectiveSize(size));
}

bool Window::isMouseLocked() const
{
    return impl->host.isMouseLocked();
}

bool Window::isKeyPressed(uint16_t virtualKeyCode) const
{
    return impl->isKeyPressed(virtualKeyCode);
}

ModifierKeys Window::getModifiers() const
{
    return impl->getModifiers();
}

} // namespace eacp::Graphics
