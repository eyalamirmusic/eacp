#include "Clipboard.h"

#include "../Utils/Strings.h"
#include "../Utils/WinInclude.h"

#include <shellapi.h>
#include <shlobj.h>

#include <cstring>
#include <cwchar>

namespace eacp::Clipboard
{
namespace
{
bool openClipboardWithRetry(HWND owner)
{
    for (auto attempt = 0; attempt < 5; ++attempt)
    {
        if (OpenClipboard(owner))
            return true;

        Sleep(10);
    }

    return false;
}

} // namespace

std::string getText()
{
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT))
        return {};

    if (!openClipboardWithRetry(nullptr))
        return {};

    auto result = std::string {};
    auto handle = GetClipboardData(CF_UNICODETEXT);

    if (handle != nullptr)
    {
        // Owned by the clipboard: never freed.
        if (const auto* data = static_cast<const wchar_t*>(GlobalLock(handle)))
        {
            result = Strings::narrow({data, std::wcslen(data)});
            GlobalUnlock(handle);
        }
    }

    CloseClipboard();
    return result;
}

bool hasText()
{
    return IsClipboardFormatAvailable(CF_UNICODETEXT) != 0;
}

bool copyText(std::string_view text)
{
    auto wide = Strings::widen(text);

    auto bytes = (wide.size() + 1) * sizeof(wchar_t);
    auto handle = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!handle)
        return false;

    auto* data = static_cast<wchar_t*>(GlobalLock(handle));
    if (!data)
    {
        GlobalFree(handle);
        return false;
    }

    std::memcpy(data, wide.c_str(), bytes);
    GlobalUnlock(handle);

    if (!openClipboardWithRetry(nullptr))
    {
        GlobalFree(handle);
        return false;
    }

    auto ok =
        EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, handle) != nullptr;
    CloseClipboard();

    if (!ok)
        GlobalFree(handle);

    return ok;
}

bool copyFiles(const Vector<std::string>& paths)
{
    if (paths.empty())
        return false;

    auto widePaths = Vector<std::wstring> {};
    auto pathChars = 1;

    for (const auto& path: paths)
    {
        auto wide = Strings::widen(path);

        if (wide.empty())
            continue;

        pathChars += (int) wide.size() + 1;
        widePaths.push_back(std::move(wide));
    }

    if (widePaths.empty())
        return false;

    auto bytes = sizeof(DROPFILES) + (std::size_t) pathChars * sizeof(wchar_t);
    auto handle = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!handle)
        return false;

    auto* dropFiles = static_cast<DROPFILES*>(GlobalLock(handle));
    if (!dropFiles)
    {
        GlobalFree(handle);
        return false;
    }

    dropFiles->pFiles = sizeof(DROPFILES);
    dropFiles->fWide = TRUE;

    auto* cursor = reinterpret_cast<wchar_t*>(reinterpret_cast<char*>(dropFiles)
                                              + sizeof(DROPFILES));
    for (const auto& path: widePaths)
    {
        std::memcpy(cursor, path.c_str(), path.size() * sizeof(wchar_t));
        cursor += path.size() + 1;
    }

    GlobalUnlock(handle);

    if (!openClipboardWithRetry(nullptr))
    {
        GlobalFree(handle);
        return false;
    }

    auto ok = EmptyClipboard() && SetClipboardData(CF_HDROP, handle) != nullptr;
    CloseClipboard();

    if (!ok)
        GlobalFree(handle);

    return ok;
}

Vector<std::string> getFiles()
{
    if (!IsClipboardFormatAvailable(CF_HDROP))
        return {};

    if (!openClipboardWithRetry(nullptr))
        return {};

    auto paths = Vector<std::string> {};

    // Owned by the clipboard: never DragFinish'd.
    if (auto* drop = static_cast<HDROP>(GetClipboardData(CF_HDROP)))
    {
        const auto count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);

        for (auto index = UINT {0}; index < count; ++index)
        {
            const auto length = DragQueryFileW(drop, index, nullptr, 0);

            if (length == 0)
                continue;

            auto wide = std::wstring(length + 1, L'\0');
            DragQueryFileW(drop, index, wide.data(), length + 1);
            wide.resize(length);

            paths.add(Strings::narrow(wide));
        }
    }

    CloseClipboard();
    return paths;
}

bool hasFiles()
{
    return IsClipboardFormatAvailable(CF_HDROP) != 0;
}
} // namespace eacp::Clipboard
