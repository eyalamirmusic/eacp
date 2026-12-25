#include <eacp/Core/Utils/WinInclude.h>

#include "DarkMode-Windows.h"
#include "SystemAppearance.h"
#include "SystemAppearanceChanges.h"

#include <eacp/Core/Threads/ThreadUtils.h>

#include <dwmapi.h>
#pragma comment(lib, "Dwmapi.lib")
#pragma comment(lib, "Advapi32.lib")

namespace eacp::Graphics
{
namespace
{
enum class PreferredAppMode
{
    Default = 0,
    AllowDark = 1,
    ForceDark = 2,
    ForceLight = 3,
};

using SetPreferredAppModeFn = PreferredAppMode(WINAPI*)(PreferredAppMode);
using FlushMenuThemesFn = void(WINAPI*)();

struct UxThemeDarkMode
{
    UxThemeDarkMode()
    {
        module =
            LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module)
            return;

        setPreferredAppMode =
            procAddress<SetPreferredAppModeFn>(module, MAKEINTRESOURCEA(135));
        flushMenuThemes =
            procAddress<FlushMenuThemesFn>(module, MAKEINTRESOURCEA(136));
    }

    HMODULE module = nullptr;
    SetPreferredAppModeFn setPreferredAppMode = nullptr;
    FlushMenuThemesFn flushMenuThemes = nullptr;
};

const UxThemeDarkMode& uxTheme()
{
    static const UxThemeDarkMode instance;
    return instance;
}

constexpr DWORD immersiveDarkModeAttribute = 20;
constexpr DWORD immersiveDarkModeAttributeLegacy = 19;
} // namespace

bool isSystemDarkMode()
{
    DWORD appsUseLightTheme = 1; // assume light if the key is absent
    DWORD size = sizeof(appsUseLightTheme);
    RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &appsUseLightTheme,
        &size);
    return appsUseLightTheme == 0;
}

struct SystemAppearanceObserver::Native
{
    explicit Native(const ChangeCallback& onChange)
        : changes(isSystemDarkMode(), onChange)
        , announcements(
              systemAppearanceAnnouncements(),
              [this] { changes.update(isSystemDarkMode()); },
              Listener::Modes::TriggerOnEvent)
    {
        Threads::assertMainThread();
    }

    ~Native() { Threads::assertMainThread(); }

    SystemAppearanceChanges changes;
    Listener announcements;
};

SystemAppearanceObserver::SystemAppearanceObserver(const ChangeCallback& onChange)
    : impl(onChange)
{
}

void ensureDarkModeAppInitialised()
{
    [[maybe_unused]] static const auto initialised = []
    {
        if (auto setMode = uxTheme().setPreferredAppMode)
            setMode(PreferredAppMode::AllowDark);

        refreshMenuTheme();
        return true;
    }();
}

void refreshMenuTheme()
{
    if (auto flush = uxTheme().flushMenuThemes)
        flush();
}

void applyTitleBarTheme(HWND hwnd, bool dark)
{
    if (!hwnd)
        return;

    BOOL value = dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(
            hwnd, immersiveDarkModeAttribute, &value, sizeof(value))))
        DwmSetWindowAttribute(
            hwnd, immersiveDarkModeAttributeLegacy, &value, sizeof(value));
}

bool isThemeChangeMessage(LPARAM lParam)
{
    auto* area = reinterpret_cast<const wchar_t*>(lParam);
    return area != nullptr && lstrcmpiW(area, L"ImmersiveColorSet") == 0;
}

} // namespace eacp::Graphics
