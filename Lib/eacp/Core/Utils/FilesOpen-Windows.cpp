#include "WinInclude.h"

#include "FilesPlatform.h"
#include "Strings.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <string>

namespace eacp::Detail
{
namespace
{
struct ScopedCom
{
    ScopedCom()
        : result(CoInitializeEx(nullptr,
                                COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))
    {
    }

    ~ScopedCom()
    {
        if (SUCCEEDED(result))
            CoUninitialize();
    }

    ScopedCom(const ScopedCom&) = delete;
    ScopedCom& operator=(const ScopedCom&) = delete;

    HRESULT result;
};

bool shellExecute(const wchar_t* file, const wchar_t* parameters)
{
    constexpr auto highestShellExecuteError = INT_PTR {32};

    auto result =
        ShellExecuteW(nullptr, nullptr, file, parameters, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > highestShellExecuteError;
}

bool selectInExplorer(const std::wstring& path)
{
    auto* item = ILCreateFromPathW(path.c_str());

    if (item == nullptr)
        return false;

    auto result = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    ILFree(item);

    return SUCCEEDED(result);
}
} // namespace

bool openWithSystem(const FilePath& target)
{
    auto com = ScopedCom {};
    auto path = target.wide();

    return shellExecute(path.c_str(), nullptr);
}

bool openUrlWithSystem(const std::string& url)
{
    if (url.empty())
        return false;

    auto com = ScopedCom {};
    auto wide = Strings::widen(url);

    return shellExecute(wide.c_str(), nullptr);
}

bool revealInFileManager(const FilePath& target)
{
    auto com = ScopedCom {};
    auto path = target.wide();

    if (selectInExplorer(path))
        return true;

    auto parameters = L"/select,\"" + path + L"\"";
    return shellExecute(L"explorer.exe", parameters.c_str());
}
} // namespace eacp::Detail
