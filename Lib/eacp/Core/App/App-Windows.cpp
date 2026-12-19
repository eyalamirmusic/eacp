#include "../Utils/WinInclude.h"

#include "App.h"
#include "App-Windows-FilePicker.h"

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

bool isSystemPoweringOff()
{
    return false;
}

void Detail::observeSystemPowerOff() {}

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

namespace detail
{
std::wstring buildFilterPattern(const Vector<std::string>& extensions)
{
    auto pattern = std::wstring {};
    for (const auto& extension: extensions)
    {
        if (!pattern.empty())
            pattern += L';';

        pattern += L"*.";
        pattern += Strings::widen(extension);
    }
    return pattern;
}

std::optional<std::string> shellResultToPath(const wchar_t* pickedWidePath)
{
    if (pickedWidePath == nullptr || pickedWidePath[0] == L'\0')
        return std::nullopt;

    auto out = Strings::narrow(pickedWidePath);
    if (out.empty())
        return std::nullopt;

    return out;
}

std::optional<std::string> chooseWithDialog(bool pickFolders,
                                            const FilePickerOptions& options,
                                            const ShellOpenDialog& dialog)
{
    const auto picked = dialog(pickFolders, options);
    if (!picked)
        return std::nullopt;

    return shellResultToPath(picked->c_str());
}

Vector<std::string> chooseFilesWithDialog(const FilePickerOptions& options,
                                          const ShellOpenFilesDialog& dialog)
{
    auto paths = Vector<std::string> {};

    for (const auto& picked: dialog(options))
        if (auto path = shellResultToPath(picked.c_str()))
            paths.add(std::move(*path));

    return paths;
}

std::optional<std::string> chooseSaveWithDialog(const FileSaveOptions& options,
                                                const ShellSaveDialog& dialog)
{
    const auto picked = dialog(options);
    if (!picked)
        return std::nullopt;

    return shellResultToPath(picked->c_str());
}
} // namespace detail

namespace
{
std::optional<std::wstring> fileSystemPathOf(IShellItem* item)
{
    PWSTR rawPath = nullptr;
    if (item == nullptr || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath))
        || rawPath == nullptr)
        return std::nullopt;

    auto path = std::wstring {rawPath};
    CoTaskMemFree(rawPath);
    return path;
}

Vector<std::wstring> runShellOpenDialog(bool pickFolders,
                                        const FilePickerOptions& options)
{
    const auto coInit =
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool shouldUninitialize = SUCCEEDED(coInit);
    const bool allowMultiple = !pickFolders && options.allowMultiple;

    const auto result = [&]() -> Vector<std::wstring>
    {
        auto dialog = winrt::com_ptr<IFileOpenDialog> {};
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog,
                                    nullptr,
                                    CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(dialog.put()))))
            return {};

        auto flags = FILEOPENDIALOGOPTIONS {};
        if (SUCCEEDED(dialog->GetOptions(&flags)))
        {
            flags = static_cast<FILEOPENDIALOGOPTIONS>(
                flags | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST
                | (pickFolders ? FOS_PICKFOLDERS : 0)
                | (allowMultiple ? FOS_ALLOWMULTISELECT : 0));
            dialog->SetOptions(flags);
        }

        if (!pickFolders && !options.allowedExtensions.empty())
        {
            const auto pattern =
                detail::buildFilterPattern(options.allowedExtensions);
            const COMDLG_FILTERSPEC specs[] = {
                {L"Supported files", pattern.c_str()},
                {L"All files", L"*.*"},
            };
            dialog->SetFileTypes(2, specs);
            dialog->SetFileTypeIndex(1);
        }

        if (FAILED(dialog->Show(nullptr)))
            return {};

        auto items = winrt::com_ptr<IShellItemArray> {};
        if (FAILED(dialog->GetResults(items.put())) || !items)
            return {};

        auto count = DWORD {};
        if (FAILED(items->GetCount(&count)))
            return {};

        auto paths = Vector<std::wstring> {};

        for (auto index = DWORD {}; index < count; ++index)
        {
            auto item = winrt::com_ptr<IShellItem> {};
            if (FAILED(items->GetItemAt(index, item.put())))
                continue;

            if (auto path = fileSystemPathOf(item.get()))
                paths.add(std::move(*path));
        }

        return paths;
    }();

    if (shouldUninitialize)
        CoUninitialize();

    return result;
}

std::optional<std::wstring> showShellOpenDialog(bool pickFolders,
                                                const FilePickerOptions& options)
{
    auto paths = runShellOpenDialog(pickFolders, options);

    if (paths.empty())
        return std::nullopt;

    return paths[0];
}

Vector<std::wstring> showShellOpenFilesDialog(const FilePickerOptions& options)
{
    return runShellOpenDialog(false, options);
}

std::optional<std::wstring> showShellSaveDialog(const FileSaveOptions& options)
{
    const auto coInit =
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool shouldUninitialize = SUCCEEDED(coInit);

    const auto result = [&]() -> std::optional<std::wstring>
    {
        auto dialog = winrt::com_ptr<IFileSaveDialog> {};
        if (FAILED(CoCreateInstance(CLSID_FileSaveDialog,
                                    nullptr,
                                    CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(dialog.put()))))
            return std::nullopt;

        auto flags = FILEOPENDIALOGOPTIONS {};
        if (SUCCEEDED(dialog->GetOptions(&flags)))
        {
            flags = static_cast<FILEOPENDIALOGOPTIONS>(flags | FOS_FORCEFILESYSTEM
                                                       | FOS_PATHMUSTEXIST
                                                       | FOS_OVERWRITEPROMPT);
            dialog->SetOptions(flags);
        }

        if (!options.allowedExtensions.empty())
        {
            const auto pattern =
                detail::buildFilterPattern(options.allowedExtensions);
            const COMDLG_FILTERSPEC specs[] = {
                {L"Supported files", pattern.c_str()},
                {L"All files", L"*.*"},
            };
            dialog->SetFileTypes(2, specs);
            dialog->SetFileTypeIndex(1);

            const auto defaultExtension =
                Strings::widen(options.allowedExtensions[0]);
            dialog->SetDefaultExtension(defaultExtension.c_str());
        }

        if (!options.suggestedName.empty())
        {
            const auto name = Strings::widen(options.suggestedName);
            dialog->SetFileName(name.c_str());
        }

        if (FAILED(dialog->Show(nullptr)))
            return std::nullopt;

        auto item = winrt::com_ptr<IShellItem> {};
        if (FAILED(dialog->GetResult(item.put())) || !item)
            return std::nullopt;

        return fileSystemPathOf(item.get());
    }();

    if (shouldUninitialize)
        CoUninitialize();

    return result;
}
} // namespace

Vector<std::string> chooseFiles(const FilePickerOptions& options)
{
    return detail::chooseFilesWithDialog(options, showShellOpenFilesDialog);
}

std::optional<std::string> chooseSaveFile(const FileSaveOptions& options)
{
    return detail::chooseSaveWithDialog(options, showShellSaveDialog);
}

std::optional<std::string> chooseDirectory()
{
    return detail::chooseWithDialog(true, {}, showShellOpenDialog);
}
} // namespace eacp::Apps
