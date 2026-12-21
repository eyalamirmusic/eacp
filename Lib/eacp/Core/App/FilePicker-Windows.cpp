#include "../Utils/WinInclude.h"

#include "FilePicker.h"
#include "FilePicker-Windows.h"

#include "../Utils/Strings.h"

#include <shobjidl.h>
#include <winrt/base.h>

namespace eacp::Apps
{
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
