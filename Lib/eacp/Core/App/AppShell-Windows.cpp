#include "../Utils/WinInclude.h"

#include "AppShell.h"

#include "../Utils/FilesPlatform.h"
#include "../Utils/Strings.h"

#include <shobjidl.h>
#include <wincrypt.h>
#include <winrt/base.h>

namespace eacp::Apps
{
void setDockIconVisible(bool) {}

namespace
{
HWND findMainWindow()
{
    struct Search
    {
        DWORD processId = GetCurrentProcessId();
        HWND found = nullptr;
    };

    auto search = Search {};

    EnumWindows(
        [](HWND window, LPARAM param) -> BOOL
        {
            auto& state = *reinterpret_cast<Search*>(param);

            auto owner = DWORD {};
            GetWindowThreadProcessId(window, &owner);

            if (owner != state.processId || !IsWindowVisible(window)
                || GetWindow(window, GW_OWNER) != nullptr)
                return TRUE;

            state.found = window;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&search));

    return search.found;
}

HICON createBadgeIcon(const std::string& text)
{
    const auto size = GetSystemMetrics(SM_CXSMICON);
    const auto radius = (float) size * 0.5f;

    auto isInsideDisc = [radius](int x, int y)
    {
        const auto dx = (float) x + 0.5f - radius;
        const auto dy = (float) y + 0.5f - radius;
        return dx * dx + dy * dy <= radius * radius;
    };

    auto info = BITMAPINFO {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = size;
    info.bmiHeader.biHeight = -size;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    auto color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);

    if (color == nullptr)
        return nullptr;

    auto* pixels = static_cast<std::uint32_t*>(bits);

    for (auto y = 0; y < size; ++y)
        for (auto x = 0; x < size; ++x)
            pixels[y * size + x] = isInsideDisc(x, y) ? 0xffed3b3bu : 0u;

    auto screen = GetDC(nullptr);
    auto dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);

    auto previousBitmap = SelectObject(dc, color);

    auto font = CreateFontW(-(size * 3) / 5,
                            0,
                            0,
                            0,
                            FW_BOLD,
                            FALSE,
                            FALSE,
                            FALSE,
                            DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS,
                            ANTIALIASED_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE,
                            L"Segoe UI");

    auto previousFont = SelectObject(dc, font);

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));

    auto wide = Strings::widen(text);
    auto textBounds = RECT {0, 0, size, size};

    DrawTextW(dc,
              wide.c_str(),
              (int) wide.size(),
              &textBounds,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);

    GdiFlush();

    for (auto y = 0; y < size; ++y)
        for (auto x = 0; x < size; ++x)
        {
            auto& pixel = pixels[y * size + x];
            pixel = isInsideDisc(x, y) ? pixel | 0xff000000u : 0u;
        }

    SelectObject(dc, previousFont);
    DeleteObject(font);
    SelectObject(dc, previousBitmap);
    DeleteDC(dc);

    const auto maskRowBytes = ((size + 15) / 16) * 2;
    auto maskBits = Vector<std::uint8_t>(maskRowBytes * size);
    auto mask = CreateBitmap(size, size, 1, 1, maskBits.data());

    auto iconInfo = ICONINFO {};
    iconInfo.fIcon = TRUE;
    iconInfo.hbmColor = color;
    iconInfo.hbmMask = mask;

    auto icon = CreateIconIndirect(&iconInfo);

    DeleteObject(mask);
    DeleteObject(color);

    return icon;
}
} // namespace

void setAppBadge(const std::string& text)
{
    auto window = findMainWindow();

    if (window == nullptr)
        return;

    const auto coInit =
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool shouldUninitialize = SUCCEEDED(coInit);

    {
        auto taskbar = winrt::com_ptr<ITaskbarList3> {};

        if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList,
                                       nullptr,
                                       CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(taskbar.put())))
            && SUCCEEDED(taskbar->HrInit()))
        {
            if (text.empty())
            {
                taskbar->SetOverlayIcon(window, nullptr, nullptr);
            }
            else
            {
                auto icon = createBadgeIcon(text);
                auto description = Strings::widen(text);

                taskbar->SetOverlayIcon(window, icon, description.c_str());

                if (icon != nullptr)
                    DestroyIcon(icon);
            }
        }
    }

    if (shouldUninitialize)
        CoUninitialize();
}

bool isDistributionSigned()
{
    wchar_t path[MAX_PATH] = {};

    if (GetModuleFileNameW(nullptr, path, MAX_PATH) == 0)
        return false;

    auto contentType = DWORD {};

    return CryptQueryObject(CERT_QUERY_OBJECT_FILE,
                            path,
                            CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED,
                            CERT_QUERY_FORMAT_FLAG_BINARY,
                            0,
                            nullptr,
                            &contentType,
                            nullptr,
                            nullptr,
                            nullptr,
                            nullptr)
           != FALSE;
}

void openExternalURL(const std::string& url)
{
    eacp::Detail::openUrlWithSystem(url);
}

void openURLInPlace(const std::string& url)
{
    openExternalURL(url);
}
} // namespace eacp::Apps
