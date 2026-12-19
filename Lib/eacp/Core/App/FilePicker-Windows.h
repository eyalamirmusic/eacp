#pragma once

#include "FilePicker.h"

namespace eacp::Apps::detail
{
// {"wav", "mp3"} -> L"*.wav;*.mp3".
std::wstring buildFilterPattern(const Vector<std::string>& extensions);

// Null or empty -> nullopt.
std::optional<std::string> shellResultToPath(const wchar_t* pickedWidePath);

using ShellOpenDialog = std::function<std::optional<std::wstring>(
    bool pickFolders, const FilePickerOptions& options)>;

std::optional<std::string> chooseWithDialog(bool pickFolders,
                                            const FilePickerOptions& options,
                                            const ShellOpenDialog& dialog);

using ShellOpenFilesDialog =
    std::function<Vector<std::wstring>(const FilePickerOptions& options)>;

Vector<std::string> chooseFilesWithDialog(const FilePickerOptions& options,
                                          const ShellOpenFilesDialog& dialog);

using ShellSaveDialog =
    std::function<std::optional<std::wstring>(const FileSaveOptions& options)>;

std::optional<std::string> chooseSaveWithDialog(const FileSaveOptions& options,
                                                const ShellSaveDialog& dialog);
} // namespace eacp::Apps::detail
